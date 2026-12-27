import star.json;
import star.json_extra;
import star.data_stream_extra;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.game_types;
import star.list;
import star.rpc_promise;
import star.optional;
import star.bi_map;
import star.a_star;
import star.data_stream;
import star.strong_typedef;
import star.multi_array;
import star.string;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.set;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.array;
import star.ordered_set;
import star.audio;
import star.map;
import star.periodic_function;

import star.lua_root;

import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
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
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.item_recipe;
import star.inventory_types;
import star.asset_source;
import star.assets;
import star.configuration;
import star.root;
import star.status_effect_item;
import star.effect_source_item;
import star.previewable_item;
import star.animation;
import star.particle;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.fireable_item;
import star.swingable_item;
import star.armors;
import star.drawable;
import star.pointable_item;

import star.player_inventory;

import star.uuid;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.humanoid;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.radio_message_database;
import star.player;

import star.currency_item;
import star.material_item;
import star.object_item;
import star.item_bag;
import star.small_vector;

import star.net_element_basic_fields;
import star.net_element;
import star.net_element_sync_group;

import star.net_compatibility;
import star.math_common;
import star.algorithm;
namespace Star {
namespace {

constexpr std::size_t SLOT_CAPACITY = std::size_t{1} + std::numeric_limits<std::uint8_t>::max();

std::expected<std::size_t, StarException>
bounded_integer(Json const& object, String const& key, std::size_t minimum, std::size_t maximum) {
    auto value = object.get<double>(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    // Counts alone admit 256; all other representable values are slot indices.
    if (maximum == SLOT_CAPACITY &&
        std::bit_cast<std::uint64_t>(*value) == std::bit_cast<std::uint64_t>(256.0))
        return SLOT_CAPACITY;
    if (auto index = inventory_index(*value); index && *index >= minimum && *index <= maximum)
        return *index;
    return std::unexpected(
        InventoryException::format("{} must be an integer in [{}, {}]", key, minimum, maximum));
}

// These legacy save fields are not the action-bar tool names.
constexpr std::array<std::pair<EssentialItem, std::string_view>, ESSENTIAL_ITEM_COUNT>
    ESSENTIAL_SAVE_KEYS{{{EssentialItem::BeamAxe, "beamAxe"},
                         {EssentialItem::WireTool, "wireTool"},
                         {EssentialItem::PaintTool, "paintTool"},
                         {EssentialItem::InspectionTool, "inspectionTool"}}};

}  // namespace

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::item_allowed_in_bag(std::shared_ptr<Item> const& items,
                                     String const& bagType) const {
    if (!items || items->empty())
        return true;
    return check_inventory_filter_(items, bagType);
}

bool PlayerInventory::item_allowed_as_equipment(std::shared_ptr<Item> const& item,
                                                EquipmentSlot equipmentSlot) {
    // any equipment slot can be empty
    if (!item || item->empty())
        return true;

    if (equipmentSlot == EquipmentSlot::Head || equipmentSlot == EquipmentSlot::HeadCosmetic)
        return is<HeadArmor>(item);
    else if (equipmentSlot == EquipmentSlot::Chest || equipmentSlot == EquipmentSlot::ChestCosmetic)
        return is<ChestArmor>(item);
    else if (equipmentSlot == EquipmentSlot::Legs || equipmentSlot == EquipmentSlot::LegsCosmetic)
        return is<LegsArmor>(item);
    else if (equipmentSlot == EquipmentSlot::Back || equipmentSlot == EquipmentSlot::BackCosmetic)
        return is<BackArmor>(item);
    else
        return is<ArmorItem>(item);
}

PlayerInventory::PlayerInventory(Root& root)
    : PlayerInventory(ConstructionKey{}, root, Json(), Json()) {}

[[nodiscard]] std::expected<std::shared_ptr<PlayerInventory>, StarException>
PlayerInventory::create(Root& root) {
    return create_(root, {}, {});
}

PlayerInventory::PlayerInventory(ConstructionKey, Root& root, Json inventoryConfig,
                                 Json currenciesConfig)
    : root_(root),
      inventoryConfig_(std::move(inventoryConfig)),
      currenciesConfig_(std::move(currenciesConfig)),
      customBarGroup_(0),
      equipmentVisibilityMask_(0xFFFFFFFF) {}

[[nodiscard]] std::expected<std::shared_ptr<PlayerInventory>, StarException>
PlayerInventory::create_(Root& root, Json inventoryConfig, Json currenciesConfig) {
    auto inventory =
        std::make_shared<PlayerInventory>(ConstructionKey{}, root, std::move(inventoryConfig),
                                          std::move(currenciesConfig));
    auto initialized = inventory->initialize();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return inventory;
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::initialize() {
    if (inventoryConfig_.is_null()) {
        auto assets = root_.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/player.config:inventory");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto currencies = (*assets)->json("/currencies.config");
        if (!currencies)
            return std::unexpected(std::move(currencies.error()));
        inventoryConfig_ = std::move(*config);
        currenciesConfig_ = std::move(*currencies);
    }
    auto groups = bounded_integer(inventoryConfig_, "customBarGroups", 1, SLOT_CAPACITY);
    if (!groups)
        return std::unexpected(std::move(groups.error()));
    auto indexes = bounded_integer(inventoryConfig_, "customBarIndexes", 1, SLOT_CAPACITY);
    if (!indexes)
        return std::unexpected(std::move(indexes.error()));
    auto bagConfig = inventoryConfig_.get("itemBags");
    if (!bagConfig)
        return std::unexpected(std::move(bagConfig.error()));
    auto bags = bagConfig->iterate_object();
    if (!bags)
        return std::unexpected(std::move(bags.error()));
    for (auto const& [name, config] : *bags) {
        if (is_reserved_bag_name(name))
            return std::unexpected(
                InventoryException::format("Reserved inventory bag name '{}'", name));
        auto priority = config.get<std::int64_t>("priority", 0);
        if (!priority)
            return std::unexpected(std::move(priority.error()));
        auto size = bounded_integer(config, "size", 0, SLOT_CAPACITY);
        if (!size)
            return std::unexpected(std::move(size.error()));
        // Both game traversal and legacy wire registration use name order.
        bags_[name] = std::make_shared<ItemBag>(root_, *size);
        bagsNetState_[name].resize(*size);
    }
    auto currencies = currenciesConfig_.as<JsonObject>();
    if (!currencies)
        return std::unexpected(std::move(currencies.error()));
    for (auto const& currency : *currencies)
        currencies_[currency.first] = 0;
    auto resized = customBar_.resize(*groups, *indexes);
    if (!resized)
        return std::unexpected(std::move(resized.error()));

    for (auto const& [slot, name] : EQUIPMENT_SLOT_NAMES) {
        auto& element = equipmentNetState_[slot];
        if (slot > EquipmentSlot::BackCosmetic)
            element.set_compatibility_version(9);
        auto added = add_net_element(element);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }

    for (auto& bag : bagsNetState_) {
        for (auto& element : bag.second) {
            auto added = add_net_element(element);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }
    for (std::reference_wrapper<NetElement> element :
         {std::ref<NetElement>(swapSlotNetState_), std::ref<NetElement>(trashSlotNetState_),
          std::ref<NetElement>(currenciesNetState_),
          std::ref<NetElement>(customBarGroupNetState_)}) {
        auto added = add_net_element(element.get());
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    auto netResized = customBarNetState_.resize(*groups, *indexes);
    if (!netResized)
        return std::unexpected(std::move(netResized.error()));
    for (std::size_t i = 0; i < *groups; ++i) {
        for (std::size_t j = 0; j < *indexes; ++j) {
            auto added = add_net_element(customBarNetState_(i, j));
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }
    auto selected = add_net_element(selectedActionBarNetState_);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    for (auto const& [item, name] : ESSENTIAL_ITEM_NAMES) {
        auto added = add_net_element(essentialNetState_[item]);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }

    return {};
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::items_at(InventorySlot const& slot) const {
    return retrieve_(slot);
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::stack_with(InventorySlot const& slot, std::shared_ptr<Item> const& items) {
    if (!items || items->empty())
        return {};

    auto destination = retrieve_for_mutation_(slot);
    if (!destination)
        return std::unexpected(std::move(destination.error()));
    auto& dest = destination->get();
    if (std::holds_alternative<EquipmentSlot>(slot)) {
        if (!dest && item_allowed_as_equipment(items, std::get<EquipmentSlot>(slot))) {
            auto taken = items->take(1);
            if (!taken)
                return std::unexpected(std::move(taken.error()));
            dest = std::move(*taken);
        }
    } else {
        if (dest) {
            dest->stack_with(optional_ref(items));
        } else {
            auto taken = items->take(items->count());
            if (!taken)
                return std::unexpected(std::move(taken.error()));
            dest = std::move(*taken);
        }
        normalize_item_(dest);
    }

    if (items->empty())
        return {};

    return items;
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::take_slot(InventorySlot const& slot) {
    if (std::holds_alternative<SwapSlot>(slot))
        swapReturnSlot_ = {};
    auto item = retrieve_for_mutation_(slot);
    if (!item)
        return std::unexpected(std::move(item.error()));
    return std::exchange(item->get(), {});
}

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::exchange_items(InventorySlot const& first, InventorySlot const& second) {
    auto firstResult = retrieve_for_mutation_(first);
    if (!firstResult)
        return std::unexpected(std::move(firstResult.error()));
    auto secondResult = retrieve_for_mutation_(second);
    if (!secondResult)
        return std::unexpected(std::move(secondResult.error()));
    auto& firstItems = firstResult->get();
    auto& secondItems = secondResult->get();
    if (std::holds_alternative<BagSlot>(first)) {
        auto allowed = item_allowed_in_bag(secondItems, std::get<BagSlot>(first).bagName);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (!*allowed)
            return false;
    }
    if (std::holds_alternative<BagSlot>(second)) {
        auto allowed = item_allowed_in_bag(firstItems, std::get<BagSlot>(second).bagName);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (!*allowed)
            return false;
    }
    if (std::holds_alternative<EquipmentSlot>(first) &&
        (item_safe_count(secondItems) > 1 ||
         !item_allowed_as_equipment(secondItems, std::get<EquipmentSlot>(first))))
        return false;
    if (std::holds_alternative<EquipmentSlot>(second) &&
        (item_safe_count(firstItems) > 1 ||
         !item_allowed_as_equipment(firstItems, std::get<EquipmentSlot>(second))))
        return false;

    std::swap(firstItems, secondItems);
    swap_custom_bar_links_(first, second);

    return true;
}

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::set_item(InventorySlot const& slot, std::shared_ptr<Item> const& item) {
    if (item && item->empty())
        return set_item(slot, {});

    if (auto currencyItem = as<CurrencyItem>(item)) {
        auto added = add_currency(currencyItem->currency_type(), currencyItem->total_value());
        if (!added)
            return std::unexpected(std::move(added.error()));
        return true;
    } else if (std::holds_alternative<EquipmentSlot>(slot)) {
        if (item_allowed_as_equipment(item, std::get<EquipmentSlot>(slot))) {
            equipment_[std::get<EquipmentSlot>(slot)] = item;
            return true;
        }
    } else if (std::holds_alternative<SwapSlot>(slot)) {
        swapSlot_ = item;
        return true;
    } else if (std::holds_alternative<TrashSlot>(slot)) {
        trashSlot_ = item;
        return true;
    } else {
        auto const& bs = std::get<BagSlot>(slot);
        auto allowed = item_allowed_in_bag(item, bs.bagName);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed) {
            auto bag = bags_.find_ref(bs.bagName);
            if (!bag)
                return std::unexpected(ItemException("Invalid inventory bag"));
            auto assigned = bag->get()->set_item(bs.index, item);
            if (!assigned)
                return std::unexpected(std::move(assigned.error()));
            return true;
        }
    }

    return false;
}

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::consume_slot(InventorySlot const& slot, std::uint64_t count) {
    if (count == 0)
        return true;

    auto result = retrieve_for_mutation_(slot);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto& item = result->get();
    if (!item)
        return false;

    bool consumed = item->consume(count);
    normalize_item_(item);

    return consumed;
}

bool PlayerInventory::slot_valid(InventorySlot const& slot) const {
    if (std::holds_alternative<EquipmentSlot>(slot))
        return std::to_underlying(std::get<EquipmentSlot>(slot)) < EQUIPMENT_SLOT_NAMES.size();
    if (std::holds_alternative<BagSlot>(slot)) {
        auto const& bagSlot = std::get<BagSlot>(slot);
        auto bag = bags_.find_ref(bagSlot.bagName);
        return bag && bagSlot.index < bag->get()->size();
    }
    return true;
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::add_items(std::shared_ptr<Item> items) {
    if (!items || items->empty())
        return {};

    // First, add coins as monetary value.
    if (auto currencyItem = as<CurrencyItem>(items)) {
        auto added = add_currency(currencyItem->currency_type(), currencyItem->total_value());
        if (!added)
            return std::unexpected(std::move(added.error()));
        return {};
    }

    // Then, try adding equipment to the equipment slots.
    for (auto slot :
         {EquipmentSlot::Head, EquipmentSlot::Chest, EquipmentSlot::Legs, EquipmentSlot::Back}) {
        if (!items->empty() && item_allowed_as_equipment(items, slot) && !equipment(slot)) {
            auto taken = items->take(1);
            if (!taken)
                return std::unexpected(std::move(taken.error()));
            equipment_[slot] = std::move(*taken);
        }
    }

    if (is<MaterialItem>(items)) {
        auto primary = primary_held_item();
        if (!primary)
            return std::unexpected(std::move(primary.error()));
        if (*primary && *primary != items) {
            (*primary)->stack_with(optional_ref(items));
            if (items->empty())
                return std::shared_ptr<Item>();
        }
    }

    // Then, finally the bags
    return add_to_bags(std::move(items));
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::add_to_bags(std::shared_ptr<Item> items) {
    if (!items || items->empty())
        return {};

    for (auto const& [name, bag] : bags_) {
        auto allowed = item_allowed_in_bag(items, name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (!*allowed)
            continue;

        auto inserted = bag->insert_items(std::move(items));
        if (inserted.insertedSlot) {
            auto added = auto_add_to_custom_bar_(
                BagSlot{name, static_cast<std::uint8_t>(*inserted.insertedSlot)});
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        items = std::move(inserted.leftover);
        if (!items)
            break;
    }

    return items;
}

[[nodiscard]] std::expected<std::uint64_t, StarException>
PlayerInventory::items_can_fit(std::shared_ptr<Item> const& items) const {
    if (!items || items->empty())
        return 0;

    if (is<CurrencyItem>(items))
        return items->count();

    auto count = items->count();
    auto remaining = count;
    for (auto slot :
         {EquipmentSlot::Head, EquipmentSlot::Chest, EquipmentSlot::Legs, EquipmentSlot::Back}) {
        if (item_allowed_as_equipment(items, slot) && !equipment(slot) && --remaining == 0)
            return count;
    }

    ItemBag::FitQuery query(*items, remaining);
    if (is<MaterialItem>(items)) {
        auto primary = primary_held_item();
        if (!primary)
            return std::unexpected(std::move(primary.error()));
        if (*primary)
            query.try_stack(**primary);
    }

    for (auto const& [name, bag] : bags_) {
        if (!query.remaining())
            break;
        auto allowed = item_allowed_in_bag(items, name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed)
            bag->fit_in(query);
    }

    return count - query.remaining();
}

namespace {

using ItemSlot = std::shared_ptr<Item>;
using ItemSlotRef = std::reference_wrapper<ItemSlot const>;

// Keep small requests inline; index a larger request only if it looks back.
struct StackAmounts {
    struct Entry {
        ItemSlotRef slot;
        std::uint64_t count;
    };

    std::optional<std::reference_wrapper<std::uint64_t>> find(ItemSlot const& slot) {
        if (entries.size() <= INLINE_CAPACITY) {
            for (auto& entry : entries) {
                if (entry.slot.get() == slot)
                    return std::ref(entry.count);
            }
            return {};
        }

        if (!index) {
            index.emplace();
            index->reserve(entries.size());
            for (std::size_t i = 0; i < entries.size(); ++i)
                index->try_emplace(entries[i].slot, i);
        }
        auto found = index->find_ref(std::cref(slot));
        if (found)
            return std::ref(entries[found->get()].count);
        return {};
    }

    void append(ItemSlot const& slot, std::uint64_t count) {
        if (index)
            index->try_emplace(std::cref(slot), entries.size());
        entries.push_back({std::cref(slot), count});
    }

    bool first_visit(ItemSlot const& slot) {
        if (slot.use_count() == 1)
            return true;
        if (find(slot))
            return false;
        append(slot, 0);
        return true;
    }

    static constexpr std::size_t INLINE_CAPACITY = 8;
    SmallVector<Entry, INLINE_CAPACITY> entries;
    std::optional<HashMap<ItemSlotRef, std::size_t, std::hash<ItemSlot>, std::equal_to<ItemSlot>>>
        index;
};

}  // namespace

template <std::predicate<std::shared_ptr<Item> const&> Visit>
void PlayerInventory::visit_debit_slots_(Visit&& visit) const {
    // A manageable alias must not drain a stack also held as an essential item.
    SmallVector<ItemSlotRef, ESSENTIAL_ITEM_COUNT> protectedStacks;
    for (auto const& [essential, item] : essential_) {
        if (item && item.use_count() > 1)
            protectedStacks.push_back(std::cref(item));
    }
    auto continueAfter = [&](ItemSlot const& item) {
        if (!item || item->empty())
            return true;
        if (!protectedStacks.empty() && item.use_count() > 1) {
            for (auto protectedStack : protectedStacks) {
                if (protectedStack.get() == item)
                    return true;
            }
        }
        return visit(item);
    };
    for (auto const& [name, bag] : bags_) {
        for (auto const& item : bag->item_slots()) {
            if (!continueAfter(item))
                return;
        }
    }
    for (auto const& [position, item] : equipment_) {
        if (!continueAfter(item))
            return;
    }
    if (continueAfter(swapSlot_))
        continueAfter(trashSlot_);
}

struct PlayerInventory::ItemDebitPlan {
    std::uint64_t plan(PlayerInventory const& inventory, ItemDescriptor const& descriptor,
                       std::uint64_t remaining, bool exactMatch) {
        if (!remaining)
            return 0;
        auto const requested = remaining;
        bool const priorDebits = !deductions.entries.empty();
        inventory.visit_debit_slots_([&](ItemSlot const& item) {
            if (!item->matches(descriptor, exactMatch))
                return true;
            auto const planned =
                (priorDebits || item.use_count() > 1) ? deductions.find(item) : std::nullopt;
            auto const take = std::min(remaining, item->count() - (planned ? planned->get() : 0));
            if (take) {
                if (planned)
                    planned->get() += take;
                else
                    deductions.append(item, take);
                remaining -= take;
            }
            return remaining != 0;
        });
        return requested - remaining;
    }

    bool commit() const {
        bool exhausted = false;
        for (auto const& [slot, count] : deductions.entries) {
            auto& item = *slot.get();
            auto const remaining = item.count() - count;
            item.set_count(remaining, true);
            exhausted |= remaining == 0;
        }
        return exhausted;
    }

    static void clear_exhausted(PlayerInventory& inventory) {
        for (auto const& [name, bag] : inventory.bags_)
            bag->cleanup();
        for (auto& [position, item] : inventory.equipment_)
            normalize_item_(item);
        normalize_item_(inventory.swapSlot_);
        normalize_item_(inventory.trashSlot_);
    }

    StackAmounts deductions;
};

std::uint64_t PlayerInventory::count_debit_items_(ItemDescriptor const& descriptor, bool exactMatch,
                                                  std::uint64_t limit) const {
    if (!limit)
        return 0;

    StackAmounts seen;
    std::uint64_t total = 0;
    visit_debit_slots_([&](ItemSlot const& item) {
        if (item->matches(descriptor, exactMatch) && seen.first_visit(item))
            total += std::min(item->count(), limit - total);
        return total < limit;
    });
    return total;
}

bool PlayerInventory::has_item(ItemDescriptor const& descriptor, bool exactMatch) const {
    return count_debit_items_(descriptor, exactMatch, descriptor.count()) == descriptor.count();
}

std::uint64_t PlayerInventory::has_count_of_item(ItemDescriptor const& descriptor,
                                                 bool exactMatch) const {
    return count_debit_items_(descriptor, exactMatch, std::numeric_limits<std::uint64_t>::max());
}

bool PlayerInventory::consume_items(ItemDescriptor const& descriptor, bool exactMatch) {
    auto const requested = descriptor.count();
    if (!requested)
        return true;

    ItemDebitPlan plan;
    if (plan.plan(*this, descriptor, requested, exactMatch) != requested)
        return false;
    if (plan.commit())
        ItemDebitPlan::clear_exhausted(*this);
    return true;
}

std::expected<bool, StarException> PlayerInventory::consume_recipe(ItemRecipe const& recipe,
                                                                   std::uint64_t batches) {
    constexpr auto MAXIMUM = std::numeric_limits<std::uint64_t>::max();
    if (recipe.output.is_empty() || batches > MAXIMUM / recipe.output.count())
        return false;
    return consume_recipe_inputs(recipe, batches);
}

bool PlayerInventory::consume_recipe_inputs(ItemRecipe const& recipe, std::uint64_t batches) {
    constexpr auto MAXIMUM = std::numeric_limits<std::uint64_t>::max();
    if (!batches)
        return false;

    struct CurrencyDebit {
        std::reference_wrapper<std::uint64_t> balance;
        std::uint64_t count;
    };
    SmallVector<CurrencyDebit, 4> currencyDebits;
    for (auto const& [name, count] : recipe.currencyInputs) {
        if (count) {
            auto balance = currencies_.find_ref(name);
            if (!balance || batches > balance->get() / count)
                return false;
            currencyDebits.push_back({*balance, count * batches});
        }
    }

    ItemDebitPlan itemDebits;
    for (auto const& input : recipe.inputs) {
        if (input.count() > MAXIMUM / batches)
            return false;
        auto const count = input.count() * batches;
        if (itemDebits.plan(*this, input, count, recipe.matchInputParameters) != count)
            return false;
    }

    auto const exhausted = itemDebits.commit();
    for (auto const& [balance, count] : currencyDebits)
        balance.get() -= count;
    if (exhausted)
        ItemDebitPlan::clear_exhausted(*this);
    return true;
}

[[nodiscard]] std::expected<ItemDescriptor, StarException>
PlayerInventory::take_items(ItemDescriptor const& descriptor, bool takePartial, bool exactMatch) {
    auto const requested = descriptor.count();
    if (!requested)
        return descriptor;

    ItemDebitPlan plan;
    auto const taken = plan.plan(*this, descriptor, requested, exactMatch);
    if (!taken || (!takePartial && taken != requested))
        return {};

    auto result = descriptor.with_count(taken);
    if (plan.commit())
        ItemDebitPlan::clear_exhausted(*this);
    return result;
}

std::expected<RecipeStock, StarException> PlayerInventory::available_items() const {
    RecipeStock stock;
    StackAmounts seen;
    visit_debit_slots_([&](ItemSlot const& item) {
        if (seen.first_visit(item))
            stock.add(item->descriptor());
        return true;
    });
    return stock;
}

std::shared_ptr<HeadArmor> PlayerInventory::head_armor() const {
    return as<HeadArmor>(equipment(EquipmentSlot::Head));
}

std::shared_ptr<ChestArmor> PlayerInventory::chest_armor() const {
    return as<ChestArmor>(equipment(EquipmentSlot::Chest));
}

std::shared_ptr<LegsArmor> PlayerInventory::legs_armor() const {
    return as<LegsArmor>(equipment(EquipmentSlot::Legs));
}

std::shared_ptr<BackArmor> PlayerInventory::back_armor() const {
    return as<BackArmor>(equipment(EquipmentSlot::Back));
}

std::shared_ptr<HeadArmor> PlayerInventory::head_cosmetic() const {
    return as<HeadArmor>(equipment(EquipmentSlot::HeadCosmetic));
}

std::shared_ptr<ChestArmor> PlayerInventory::chest_cosmetic() const {
    return as<ChestArmor>(equipment(EquipmentSlot::ChestCosmetic));
}

std::shared_ptr<LegsArmor> PlayerInventory::legs_cosmetic() const {
    return as<LegsArmor>(equipment(EquipmentSlot::LegsCosmetic));
}

std::shared_ptr<BackArmor> PlayerInventory::back_cosmetic() const {
    return as<BackArmor>(equipment(EquipmentSlot::BackCosmetic));
}

std::shared_ptr<ArmorItem> PlayerInventory::equipment(EquipmentSlot slot, bool testMask) const {
    if (testMask && !equipment_visibility(slot))
        return {};

    auto item = equipment_.value(slot);
    return item && !item->empty() ? as<ArmorItem>(item) : std::shared_ptr<ArmorItem>();
}

std::shared_ptr<ItemBag const> PlayerInventory::bag_contents(String const& type) const {
    auto bag = bags_.find_ref(type);
    return bag ? bag->get() : nullptr;
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::condense_bag_stacks(String const& bagType) {
    auto entry = bags_.find_ref(bagType);
    if (!entry)
        return std::unexpected(ItemException("Invalid inventory bag"));
    auto condensed = entry->get()->condense_stacks();
    if (!condensed)
        return std::unexpected(std::move(condensed.error()));
    for (std::size_t i = 0; i < customBar_.extent(0); ++i) {
        for (std::size_t j = 0; j < customBar_.extent(1); ++j) {
            auto& link = customBar_(i, j);
            for (auto slotRef : {std::ref(link.primary), std::ref(link.secondary)}) {
                auto& slot = slotRef.get();
                if (slot) {
                    if (std::holds_alternative<BagSlot>(*slot) &&
                        std::get<BagSlot>(*slot).bagName == bagType) {
                        auto item = std::as_const(*entry->get()).at(std::get<BagSlot>(*slot).index);
                        if (!item)
                            return std::unexpected(std::move(item.error()));
                        if (!*item)
                            slot.reset();
                    }
                }
            }
        }
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::sort_bag(String const& bagType) {
    auto entry = bags_.find_ref(bagType);
    if (!entry)
        return std::unexpected(ItemException("Invalid inventory bag"));
    auto& bag = *entry->get();
    // A bag has at most 256 slots. Sort their indices, not the owning pointers:
    // the inverse permutation also remaps both halves of every affected link.
    std::array<std::uint8_t, SLOT_CAPACITY> order;
    std::array<std::uint8_t, SLOT_CAPACITY> destination;
    std::array<ItemType, SLOT_CAPACITY> slotTypes;
    auto database = root_.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    Map<String, ItemType> types;
    auto& items = bag.items();
    for (std::size_t i = 0; i < items.size(); ++i) {
        order[i] = static_cast<std::uint8_t>(i);
        auto const& item = items[i];
        if (!item)
            continue;
        auto found = types.find(item->name());
        if (found == types.end()) {
            auto length = item->name().size();
            if (!length)
                return std::unexpected(std::move(length.error()));
            auto type = (*database)->item_type(item->name());
            if (!type)
                return std::unexpected(std::move(type.error()));
            slotTypes[i] = types[item->name()] = *type;
        } else {
            slotTypes[i] = found->second;
        }
    }
    std::ranges::sort(std::span(order).first(items.size()),
                      [&](std::uint8_t left, std::uint8_t right) {
                          auto const& a = items[left];
                          auto const& b = items[right];
                          if (a && !b)
                              return true;
                          if (!a)
                              return false;
                          if (slotTypes[left] != slotTypes[right])
                              return slotTypes[left] < slotTypes[right];
                          if (a->rarity() != b->rarity())
                              return a->rarity() > b->rarity();
                          if (a->name().utf8() != b->name().utf8())
                              return a->name().utf8() < b->name().utf8();
                          return a->count() > b->count();
                      });
    for (std::size_t i = 0; i < items.size(); ++i)
        destination[order[i]] = static_cast<std::uint8_t>(i);
    auto remap = [&](std::optional<InventorySlot>& slot) {
        if (!slot || !std::holds_alternative<BagSlot>(*slot))
            return;
        auto& target = std::get<BagSlot>(*slot);
        if (target.bagName != bagType)
            return;
        if (target.index >= items.size() || !items[target.index])
            slot.reset();
        else
            target.index = destination[target.index];
    };
    for (std::size_t i = 0; i < customBar_.extent(0); ++i) {
        for (std::size_t j = 0; j < customBar_.extent(1); ++j) {
            auto& link = customBar_(i, j);
            remap(link.primary);
            remap(link.secondary);
        }
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        while (destination[i] != i) {
            auto next = destination[i];
            std::swap(items[i], items[next]);
            std::swap(destination[i], destination[next]);
        }
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::shift_swap(InventorySlot const& slot) {
    normalize_item_(swapSlot_);
    if (std::holds_alternative<EquipmentSlot>(slot)) {
        if (item_allowed_as_equipment(swapSlot_, std::get<EquipmentSlot>(slot))) {
            auto result = retrieve_for_mutation_(slot);
            if (!result)
                return std::unexpected(std::move(result.error()));
            auto& equipSlot = result->get();
            if (item_safe_count(swapSlot_) <= 1) {
                std::swap(swapSlot_, equipSlot);
                swap_custom_bar_links_(SwapSlot(), slot);
            } else if (item_safe_count(equipSlot) == 0) {
                auto taken = swapSlot_->take(1);
                if (!taken)
                    return std::unexpected(std::move(taken.error()));
                equipSlot = std::move(*taken);
            }
        }
    } else if (std::holds_alternative<TrashSlot>(slot)) {
        normalize_item_(trashSlot_);
        std::swap(swapSlot_, trashSlot_);
        swap_custom_bar_links_(SwapSlot(), slot);
    } else if (std::holds_alternative<BagSlot>(slot)) {
        auto const& bs = std::get<BagSlot>(slot);
        auto allowed = item_allowed_in_bag(swapSlot_, bs.bagName);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed) {
            auto bag = bags_.find_ref(bs.bagName);
            if (!bag)
                return std::unexpected(ItemException("Invalid inventory bag"));
            auto swapped = bag->get()->swap_items(bs.index, swapSlot_);
            if (!swapped)
                return std::unexpected(std::move(swapped.error()));
            swapSlot_ = std::move(*swapped);
            swap_custom_bar_links_(SwapSlot(), slot);
        }
    }
    normalize_item_(swapSlot_);

    if (!swapSlot_)
        swapReturnSlot_ = {};
    else
        swapReturnSlot_ = slot;
    return {};
}

[[nodiscard]] std::expected<bool, StarException> PlayerInventory::clear_swap() {
    normalize_item_(swapSlot_);
    auto trySlot = [&](InventorySlot const& slot) -> std::expected<void, StarException> {
        if (!swapSlot_)
            return {};
        auto stacked = stack_with(slot, swapSlot_);
        if (!stacked)
            return std::unexpected(std::move(stacked.error()));
        swapSlot_ = std::move(*stacked);
        if (!swapSlot_)
            swap_custom_bar_links_(SwapSlot(), slot);
        return {};
    };
    auto returnSlot = std::exchange(swapReturnSlot_, {});
    std::optional<bool> returnBagAllowed;
    if (swapSlot_ && returnSlot && !std::holds_alternative<SwapSlot>(*returnSlot)) {
        if (std::holds_alternative<BagSlot>(*returnSlot)) {
            auto allowed = item_allowed_in_bag(swapSlot_, std::get<BagSlot>(*returnSlot).bagName);
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            returnBagAllowed = *allowed;
        }
        if (returnBagAllowed.value_or(true)) {
            auto tried = trySlot(*returnSlot);
            if (!tried)
                return std::unexpected(std::move(tried.error()));
        }
    }
    for (auto slot :
         {EquipmentSlot::Head, EquipmentSlot::Chest, EquipmentSlot::Legs, EquipmentSlot::Back}) {
        auto tried = trySlot(slot);
        if (!tried)
            return std::unexpected(std::move(tried.error()));
    }
    for (auto const& [name, bag] : bags_) {
        if (!swapSlot_)
            break;
        if (!bag->size())
            continue;
        if (returnBagAllowed && std::get<BagSlot>(*returnSlot).bagName == name) {
            if (!*returnBagAllowed)
                continue;
        } else {
            auto allowed = item_allowed_in_bag(swapSlot_, name);
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            if (!*allowed)
                continue;
        }

        for (std::size_t i = 0; i < bag->size() && swapSlot_; ++i) {
            auto tried = trySlot(BagSlot{name, static_cast<std::uint8_t>(i)});
            if (!tried)
                return std::unexpected(std::move(tried.error()));
        }
    }
    return !swapSlot_;
}

std::shared_ptr<Item> PlayerInventory::swap_slot_item() const {
    return swapSlot_ && !swapSlot_->empty() ? swapSlot_ : std::shared_ptr<Item>();
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::set_swap_slot_item(std::shared_ptr<Item> const& items) {
    if (auto currencyItem = as<CurrencyItem>(items)) {
        auto added = add_currency(currencyItem->currency_type(), currencyItem->total_value());
        if (!added)
            return std::unexpected(std::move(added.error()));
        swapSlot_ = {};
    } else {
        swapSlot_ = items;
        normalize_item_(swapSlot_);
        auto added = auto_add_to_custom_bar_(SwapSlot());
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return {};
}

std::shared_ptr<Item> PlayerInventory::essential_item(EssentialItem essentialItem) const {
    return essential_.value(essentialItem);
}

void PlayerInventory::set_essential_item(EssentialItem essentialItem, std::shared_ptr<Item> item) {
    essential_[essentialItem] = std::move(item);
}

StringMap<std::uint64_t> PlayerInventory::available_currencies() const {
    return currencies_;
}

std::uint64_t PlayerInventory::currency(String const& currencyType) const {
    return currencies_.value(currencyType, 0);
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::add_currency(String const& currencyType, std::uint64_t amount) {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/currencies.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto currency = config->get(currencyType);
    if (!currency)
        return std::unexpected(std::move(currency.error()));
    auto maximum =
        currency->get<std::uint64_t>("playerMax", std::numeric_limits<std::uint64_t>::max());
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    auto& balance = currencies_[currencyType];
    balance = std::min(balance, *maximum);
    balance += std::min(amount, *maximum - balance);
    return {};
}

bool PlayerInventory::consume_currency(String const& currencyType, std::uint64_t amount) {
    if (!amount)
        return true;
    auto balance = currencies_.find(currencyType);
    if (balance == currencies_.end() || balance->second < amount)
        return false;
    balance->second -= amount;
    return true;
}

[[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
PlayerInventory::custom_bar_primary_slot(std::size_t index) const {
    auto link = customBar_.at(customBarGroup_, index);
    if (!link)
        return std::unexpected(std::move(link.error()));
    return link->get().primary;
}

[[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
PlayerInventory::custom_bar_secondary_slot(std::size_t index) const {
    auto link = customBar_.at(customBarGroup_, index);
    if (!link)
        return std::unexpected(std::move(link.error()));
    return link->get().secondary;
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::set_custom_bar_primary_slot(std::size_t index, std::optional<InventorySlot> slot) {
    if (slot) {
        auto item = items_at(*slot);
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (!*item)
            slot.reset();
    }
    auto link = customBar_.at(customBarGroup_, index);
    if (!link)
        return std::unexpected(std::move(link.error()));
    auto& cbl = link->get();
    if (slot && cbl.secondary == slot)
        std::swap(cbl.primary, cbl.secondary);
    else
        cbl.primary = std::move(slot);
    return {};
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::set_custom_bar_secondary_slot(std::size_t index,
                                               std::optional<InventorySlot> slot) {
    auto link = customBar_.at(customBarGroup_, index);
    if (!link)
        return std::unexpected(std::move(link.error()));
    auto& cbl = link->get();
    if (slot) {
        auto item = items_at(*slot);
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (!*item || item_safe_two_handed(*item))
            slot.reset();
    }
    bool primaryTwoHanded = false;
    if (cbl.primary) {
        auto item = items_at(*cbl.primary);
        if (!item)
            return std::unexpected(std::move(item.error()));
        primaryTwoHanded = item_safe_two_handed(*item);
    }
    if (cbl.primary && cbl.primary == slot && !primaryTwoHanded)
        std::swap(cbl.primary, cbl.secondary);
    else {
        cbl.secondary = std::move(slot);
        if (primaryTwoHanded)
            cbl.primary.reset();
    }
    return {};
}

std::expected<void, StarException> PlayerInventory::link_custom_bar_swap(std::size_t index,
                                                                         bool primary) {
    if (auto item = swap_slot_item()) {
        auto linked = primary || item->two_handed()
                          ? set_custom_bar_primary_slot(index, InventorySlot(SwapSlot()))
                          : set_custom_bar_secondary_slot(index, InventorySlot(SwapSlot()));
        if (!linked)
            return std::unexpected(std::move(linked.error()));
        return clear_swap().transform([](bool) {});
    }
    if (index >= custom_bar_indexes())
        return std::unexpected(InventoryException("Invalid custom bar index"));
    return select_action_bar_location(static_cast<CustomBarIndex>(index));
}

std::expected<void, StarException> PlayerInventory::clear_custom_bar_link(std::size_t index,
                                                                          bool primary) {
    auto link = customBar_.at(customBarGroup_, index);
    if (!link)
        return std::unexpected(std::move(link.error()));
    if (!primary && link->get().primary) {
        auto item = items_at(*link->get().primary);
        if (!item)
            return std::unexpected(std::move(item.error()));
        primary = item_safe_two_handed(*item);
    }
    return primary ? set_custom_bar_primary_slot(index, {})
                   : set_custom_bar_secondary_slot(index, {});
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::add_to_custom_bar(InventorySlot slot) {
    if (!slot_valid(slot))
        return std::unexpected(InventoryException("Invalid custom bar link"));
    for (std::size_t j = 0; j < customBar_.extent(1); ++j) {
        auto result = customBar_.at(customBarGroup_, j);
        if (!result)
            return std::unexpected(std::move(result.error()));
        auto& cbl = result->get();
        if (!cbl.primary && !cbl.secondary) {
            cbl.primary.emplace(std::move(slot));
            break;
        }
    }
    return {};
}

std::uint8_t PlayerInventory::custom_bar_group() const {
    return customBarGroup_;
}

std::expected<void, StarException> PlayerInventory::set_custom_bar_group(std::uint64_t group) {
    if (group >= custom_bar_groups())
        return std::unexpected(InventoryException("Invalid custom bar group"));
    customBarGroup_ = static_cast<std::uint8_t>(group);
    return {};
}

std::size_t PlayerInventory::custom_bar_groups() const {
    return customBar_.extent(0);
}

std::size_t PlayerInventory::custom_bar_indexes() const {
    return customBar_.extent(1);
}

SelectedActionBarLocation PlayerInventory::selected_action_bar_location() const {
    return selectedActionBar_;
}

bool PlayerInventory::action_bar_location_valid_(SelectedActionBarLocation const& location) const {
    if (std::holds_alternative<CustomBarIndex>(location))
        return std::get<CustomBarIndex>(location) < custom_bar_indexes();
    if (std::holds_alternative<EssentialItem>(location))
        return std::to_underlying(std::get<EssentialItem>(location)) < ESSENTIAL_ITEM_COUNT;
    return true;
}

std::expected<void, StarException>
PlayerInventory::select_action_bar_location(SelectedActionBarLocation location) {
    if (!action_bar_location_valid_(location))
        return std::unexpected(InventoryException("Invalid action bar location"));
    selectedActionBar_ = location;
    return {};
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::primary_held_item() const {
    if (swapSlot_ && !swapSlot_->empty())
        return swapSlot_;

    if (std::holds_alternative<EssentialItem>(selectedActionBar_))
        return essential_.value(std::get<EssentialItem>(selectedActionBar_));

    if (std::holds_alternative<CustomBarIndex>(selectedActionBar_)) {
        auto link = customBar_.at(customBarGroup_, std::get<CustomBarIndex>(selectedActionBar_));
        if (!link)
            return std::unexpected(std::move(link.error()));
        if (link->get().primary)
            return retrieve_(*link->get().primary);
    }

    return {};
}

std::expected<std::optional<std::reference_wrapper<InventorySlot const>>, StarException>
PlayerInventory::secondary_held_link_() const {
    if ((swapSlot_ && !swapSlot_->empty()) ||
        !std::holds_alternative<CustomBarIndex>(selectedActionBar_))
        return {};
    auto link = customBar_.at(customBarGroup_, std::get<CustomBarIndex>(selectedActionBar_));
    if (!link)
        return std::unexpected(std::move(link.error()));
    auto const& [primary, secondary] = link->get();
    if (primary) {
        auto item = retrieve_(*primary);
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (item_safe_two_handed(*item))
            return {};
    }
    if (secondary)
        return std::cref(*secondary);
    return {};
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::secondary_held_item() const {
    auto link = secondary_held_link_();
    if (!link)
        return std::unexpected(std::move(link.error()));
    if (*link)
        return retrieve_((*link)->get());
    return {};
}

[[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
PlayerInventory::primary_held_slot() const {
    if (swapSlot_ && !swapSlot_->empty())
        return std::optional<InventorySlot>(SwapSlot());
    if (std::holds_alternative<CustomBarIndex>(selectedActionBar_))
        return custom_bar_primary_slot(std::get<CustomBarIndex>(selectedActionBar_));
    return {};
}

[[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
PlayerInventory::secondary_held_slot() const {
    auto link = secondary_held_link_();
    if (!link)
        return std::unexpected(std::move(link.error()));
    if (*link)
        return (*link)->get();
    return {};
}

List<std::shared_ptr<Item>> PlayerInventory::pull_overflow() {
    return std::move(inventoryLoadOverflow_);
}

bool PlayerInventory::equipment_visibility(EquipmentSlot slot) const {
    return (equipmentVisibilityMask_ >> static_cast<std::uint8_t>(slot)) & 0x1;
}

void PlayerInventory::set_equipment_visibility(EquipmentSlot slot, bool visible) {
    if (visible)
        equipmentVisibilityMask_ |= (1 << static_cast<std::uint8_t>(slot));
    else
        equipmentVisibilityMask_ &= ~(1 << static_cast<std::uint8_t>(slot));
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::load(Json const& store) {
    auto database = root_.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto loadItem = [&](String const& key, std::shared_ptr<Item>& item,
                        bool optional = false) -> std::expected<void, StarException> {
        auto json = optional ? store.get(key, Json()) : store.get(key);
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto loaded = (*database)->disk_load(*json);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        item = std::move(*loaded);
        normalize_item_(item);
        return {};
    };
    Map<EquipmentSlot, std::shared_ptr<Item>> equipment;
    for (auto const& [slot, name] : EQUIPMENT_SLOT_NAMES) {
        auto loaded = loadItem(Star::format("{}Slot", name), equipment[slot], true);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    auto bags =
        store.get("itemBags").and_then([](Json const& value) { return value.iterate_object(); });
    if (!bags)
        return std::unexpected(std::move(bags.error()));
    List<std::pair<std::reference_wrapper<ItemBag>, ItemBag>> replacements;
    replacements.reserve(std::min(bags->container->size(), bags_.size()));
    List<std::shared_ptr<Item>> overflow;
    for (auto const& [name, contents] : *bags) {
        auto loaded = ItemBag::load_store(root_, contents);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        if (auto bag = bags_.find_ref(name)) {
            loaded->cleanup();
            auto excess = loaded->resize(bag->get()->size());
            if (!excess)
                return std::unexpected(std::move(excess.error()));
            overflow.append_range(std::move(*excess));
            replacements.emplace_back(std::ref(*bag->get()), std::move(*loaded));
        } else {
            overflow.append_range(std::move(loaded->items()));
        }
    }
    std::shared_ptr<Item> swapItem, trashItem;
    auto swap = loadItem("swapSlot", swapItem);
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    auto trash = loadItem("trashSlot", trashItem);
    if (!trash)
        return std::unexpected(std::move(trash.error()));
    auto currencies =
        store.get("currencies").and_then([](Json const& value) { return value.iterate_object(); });
    if (!currencies)
        return std::unexpected(std::move(currencies.error()));
    StringMap<std::uint64_t> balances;
    for (auto const& [name, value] : *currencies) {
        auto count = value.as<std::uint64_t>();
        if (!count)
            return std::unexpected(std::move(count.error()));
        balances[name] = *count;
    }
    auto group = bounded_integer(store, "customBarGroup", 0, SLOT_CAPACITY - 1);
    if (!group)
        return std::unexpected(std::move(group.error()));
    // The saved group may no longer exist after a layout change.
    auto barGroup =
        *group < custom_bar_groups() ? static_cast<std::uint8_t>(*group) : std::uint8_t{0};
    auto bar = store.get("customBar");
    if (!bar)
        return std::unexpected(std::move(bar.error()));
    MultiArray<CustomBarLink, 2> customBar(customBar_.extents());
    for (std::size_t i = 0; i < customBar.extent(0); ++i) {
        auto row = bar->get(i, JsonArray());
        if (!row)
            return std::unexpected(std::move(row.error()));
        for (std::size_t j = 0; j < customBar.extent(1); ++j) {
            auto links = row->get(j, JsonArray());
            if (!links)
                return std::unexpected(std::move(links.error()));
            for (std::size_t hand = 0; hand < 2; ++hand) {
                auto json = links->get(hand, {});
                if (!json)
                    return std::unexpected(std::move(json.error()));
                std::optional<InventorySlot> link;
                if (!json->is_null()) {
                    auto parsed = json_to_inventory_slot(*json);
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    if (slot_valid(*parsed))
                        link = std::move(*parsed);
                }
                (hand == 0 ? customBar(i, j).primary : customBar(i, j).secondary) = std::move(link);
            }
        }
    }
    auto selected = store.get("selectedActionBar");
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto location = json_to_selected_action_bar_location(*selected);
    if (!location)
        return std::unexpected(std::move(location.error()));
    auto selection =
        action_bar_location_valid_(*location) ? *location : SelectedActionBarLocation{};
    Map<EssentialItem, std::shared_ptr<Item>> essential;
    for (auto const& [item, key] : ESSENTIAL_SAVE_KEYS) {
        auto loaded = loadItem(key, essential[item]);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    auto visibility = store.opt<std::uint64_t>("equipmentVisibilityMask");
    if (!visibility)
        return std::unexpected(std::move(visibility.error()));

    // Commit only after all fallible decoding. Bags omitted by older saves keep
    // their contents; replaced bags keep the identity borrowed by consumers.
    for (auto& [live, loaded] : replacements)
        std::swap(live.get(), loaded);
    std::swap(equipment_, equipment);
    swapSlot_.swap(swapItem);
    trashSlot_.swap(trashItem);
    std::swap(essential_, essential);
    currencies_ = std::move(balances);
    customBarGroup_ = barGroup;
    customBar_ = std::move(customBar);
    selectedActionBar_ = selection;
    std::swap(inventoryLoadOverflow_, overflow);
    equipmentVisibilityMask_ = static_cast<unsigned>(visibility->value_or(0xFFFFFFFF));
    return {};
}

[[nodiscard]] std::expected<Json, StarException> PlayerInventory::store() const {
    auto database = root_.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    JsonArray bar;
    for (std::size_t i = 0; i < customBar_.extent(0); ++i) {
        JsonArray row;
        for (std::size_t j = 0; j < customBar_.extent(1); ++j) {
            auto const& link = customBar_(i, j);
            JsonArray hands;
            for (auto slotRef : {std::cref(link.primary), std::cref(link.secondary)}) {
                auto const& slot = slotRef.get();
                Json json;
                if (slot) {
                    auto encoded = json_from_inventory_slot(*slot);
                    if (!encoded)
                        return std::unexpected(std::move(encoded.error()));
                    json = std::move(*encoded);
                }
                hands.push_back(std::move(json));
            }
            row.push_back(std::move(hands));
        }
        bar.push_back(std::move(row));
    }
    JsonObject bags;
    for (auto const& bag : bags_) {
        auto encoded = bag.second->disk_store();
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        bags[bag.first] = std::move(*encoded);
    }
    JsonObject currencies;
    for (auto const& currency : currencies_)
        currencies[currency.first] = currency.second;
    auto selected = json_from_selected_action_bar_location(selectedActionBar_);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    JsonObject data{{"itemBags", std::move(bags)},
                    {"currencies", std::move(currencies)},
                    {"customBarGroup", customBarGroup_},
                    {"customBar", std::move(bar)},
                    {"selectedActionBar", std::move(*selected)},
                    {"equipmentVisibilityMask", equipmentVisibilityMask_}};
    auto saveItem = [&](String const& key,
                        std::shared_ptr<Item> const& item) -> std::expected<void, StarException> {
        auto encoded = (*database)->disk_store(item);
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        data[key] = std::move(*encoded);
        return {};
    };
    auto swap = saveItem("swapSlot", swapSlot_);
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    auto trash = saveItem("trashSlot", trashSlot_);
    if (!trash)
        return std::unexpected(std::move(trash.error()));
    for (auto const& [item, key] : ESSENTIAL_SAVE_KEYS) {
        auto saved = saveItem(key, essential_.value(item));
        if (!saved)
            return std::unexpected(std::move(saved.error()));
    }
    for (auto const& equipment : equipment_) {
        if (equipment.first <= EquipmentSlot::BackCosmetic || equipment.second) {
            auto name = enum_name<EQUIPMENT_SLOT_NAMES>(equipment.first);
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto saved = saveItem(Star::format("{}Slot", *name), equipment.second);
            if (!saved)
                return std::unexpected(std::move(saved.error()));
        }
    }
    return data;
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::for_each_item(
    std::function<std::expected<void, StarException>(InventorySlot const&, std::shared_ptr<Item>&)>
        function) {
    if (!function)
        return std::unexpected(InventoryException("Empty inventory callback"));
    auto visit = [&](InventorySlot const& slot,
                     std::shared_ptr<Item>& item) -> std::expected<void, StarException> {
        normalize_item_(item);
        if (!item)
            return {};
        auto result = function(slot, item);
        normalize_item_(item);
        return result;
    };
    for (auto& item : equipment_) {
        auto result = visit(item.first, item.second);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& bag : bags_) {
        std::optional<InventorySlot> position;
        for (std::size_t i = 0; i < bag.second->size(); ++i) {
            auto item = bag.second->at(i);
            if (!item)
                return std::unexpected(std::move(item.error()));
            auto& current = item->get();  // Mutable at() already normalized this slot.
            if (!current)
                continue;
            if (!position)
                position.emplace(std::in_place_type<BagSlot>, bag.first,
                                 static_cast<std::uint8_t>(i));
            else
                std::get<BagSlot>(*position).index = static_cast<std::uint8_t>(i);
            auto result = function(*position, current);
            normalize_item_(current);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto swap = visit(SwapSlot(), swapSlot_);
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    return visit(TrashSlot(), trashSlot_);
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::for_each_item(
    std::function<std::expected<void, StarException>(
        InventorySlot const&, std::shared_ptr<Item> const&)> function) const {
    if (!function)
        return std::unexpected(InventoryException("Empty inventory callback"));
    auto visit = [&](InventorySlot const& slot,
                     std::shared_ptr<Item> const& item) -> std::expected<void, StarException> {
        if (item && !item->empty())
            return function(slot, item);
        return {};
    };
    for (auto const& item : equipment_) {
        auto result = visit(item.first, item.second);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& bag : bags_) {
        auto const& contents = std::as_const(*bag.second);
        std::optional<InventorySlot> position;
        for (std::size_t i = 0; i < contents.size(); ++i) {
            auto item = contents.at(i);
            if (!item)
                return std::unexpected(std::move(item.error()));
            if (!*item)
                continue;
            if (!position)
                position.emplace(std::in_place_type<BagSlot>, bag.first,
                                 static_cast<std::uint8_t>(i));
            else
                std::get<BagSlot>(*position).index = static_cast<std::uint8_t>(i);
            auto result = function(*position, *item);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto swap = visit(SwapSlot(), swapSlot_);
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    return visit(TrashSlot(), trashSlot_);
}

[[nodiscard]] std::expected<List<std::shared_ptr<Item>>, StarException>
PlayerInventory::all_items() const {
    List<std::shared_ptr<Item>> items;
    auto result =
        for_each_item([&](InventorySlot const&,
                          std::shared_ptr<Item> const& item) -> std::expected<void, StarException> {
            items.push_back(item);
            return {};
        });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return items;
}

[[nodiscard]] std::expected<Map<String, std::uint64_t>, StarException>
PlayerInventory::item_summary() const {
    Map<String, std::uint64_t> summary;
    StackAmounts seen;
    visit_debit_slots_([&](ItemSlot const& item) {
        if (seen.first_visit(item)) {
            auto& count = summary[item->name()];
            count += std::min(item->count(), std::numeric_limits<std::uint64_t>::max() - count);
        }
        return true;
    });
    return summary;
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::cleanup() {
    for (auto const& bag : bags_)
        bag.second->cleanup();
    for (auto& item : equipment_)
        normalize_item_(item.second);
    normalize_item_(swapSlot_);
    normalize_item_(trashSlot_);
    for (std::size_t i = 0; i < customBar_.extent(0); ++i) {
        for (std::size_t j = 0; j < customBar_.extent(1); ++j) {
            auto& link = customBar_(i, j);
            std::shared_ptr<Item> primary, secondary;
            if (link.primary) {
                auto item = retrieve_(*link.primary);
                if (!item)
                    return std::unexpected(std::move(item.error()));
                primary = *item;
            }
            if (link.secondary) {
                auto item = retrieve_(*link.secondary);
                if (!item)
                    return std::unexpected(std::move(item.error()));
                secondary = *item;
            }
            if (!primary)
                link.primary.reset();
            if (!secondary || item_safe_two_handed(primary) || item_safe_two_handed(secondary))
                link.secondary.reset();
        }
    }
    return {};
}

void PlayerInventory::set_player(std::optional<std::reference_wrapper<Player>> player) {
    player_ = player;
}

[[nodiscard]] std::expected<std::reference_wrapper<PlayerInventory const>, StarException>
PlayerInventory::blank_inventory() const {
    if (!blankInventory_) {
        auto blank = create_(root_, inventoryConfig_, currenciesConfig_);
        if (!blank)
            return std::unexpected(std::move(blank.error()));
        blankInventory_ = std::move(*blank);
    }
    return std::cref(*blankInventory_);
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    if (player_ && !player_->get().is_master() && !rules.is_admin()) {
        auto blank = blank_inventory();
        if (!blank)
            return std::unexpected(std::move(blank.error()));
        return blank->get().net_store(ds, rules);
    }
    return NetElementSyncGroup::net_store(ds, rules);
}

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::write_net_delta(DataStream& ds, std::uint64_t version,
                                 NetCompatibilityRules rules) const {
    if (player_ && !player_->get().is_master() && !rules.is_admin()) {
        auto blank = blank_inventory();
        if (!blank)
            return std::unexpected(std::move(blank.error()));
        return blank->get().write_net_delta(ds, version, rules);
    }
    return NetElementSyncGroup::write_net_delta(ds, version, rules);
}

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::check_inventory_filter_(std::shared_ptr<Item> const& items,
                                         String const& filterName) const {
    using Filter = std::optional<std::reference_wrapper<Json const>>;
    auto selectFilter = [&](Json const& filters) -> std::expected<Filter, StarException> {
        auto named = filters.find(filterName);
        if (!named || (*named && (*named)->get().is_type(Json::Type::Object)))
            return named;
        return filters.find("default");
    };

    // Read the live parameters (merged with the item's config) each time.
    auto filters = items->instance_value("inventoryFilters");
    if (!filters)
        return std::unexpected(std::move(filters.error()));
    auto selected = filters->is_type(Json::Type::Object) ? selectFilter(*filters)
                                                         : std::expected<Filter, StarException>{};
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    if (!*selected || !(*selected)->get().is_type(Json::Type::Object)) {
        auto assets = root_.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        filters = (*assets)->json("/player.config:inventoryFilters");
        if (!filters)
            return std::unexpected(std::move(filters.error()));
        selected = selectFilter(*filters);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
    }
    if (!*selected)
        return true;

    enum class Field { Type, Tag, Category };
    struct Rule {
        String key;
        Field field;
        bool blacklist;
    };
    static const std::array rules{Rule{"typeWhitelist", Field::Type, false},
                                  Rule{"typeBlacklist", Field::Type, true},
                                  Rule{"tagWhitelist", Field::Tag, false},
                                  Rule{"tagBlacklist", Field::Tag, true},
                                  Rule{"categoryWhitelist", Field::Category, false},
                                  Rule{"categoryBlacklist", Field::Category, true}};

    std::shared_ptr<ItemDatabase const> database;
    std::optional<std::string_view> typeName;
    std::optional<StringSet> tags;
    std::optional<String> category;
    for (auto const& [key, field, blacklist] : rules) {
        auto entry = (*selected)->get().find(key);
        if (!entry)
            return std::unexpected(std::move(entry.error()));
        if (!*entry || (field == Field::Category && (*entry)->get().is_null()))
            continue;
        auto list = (*entry)->get().iterate_array();
        if (!list)
            return std::unexpected(std::move(list.error()));

        if (field != Field::Category && !database) {
            auto loaded = root_.content().get<ItemDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            database = std::move(*loaded);
        }

        bool matched = false;
        if (field == Field::Type) {
            if (!typeName) {
                auto type = database->item_type(items->name());
                if (!type)
                    return std::unexpected(std::move(type.error()));
                auto name = enum_name<ITEM_TYPE_NAMES>(*type);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                typeName = *name;
            }
            // Type lists historically ignore non-string entries.
            matched = std::ranges::any_of(*list, [&](Json const& value) {
                return value.is_type(Json::Type::String) && **value.string_ptr() == *typeName;
            });
        } else {
            if (field == Field::Tag && !tags) {
                auto loaded = database->item_tags(items->name());
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                tags = std::move(*loaded);
            } else if (field == Field::Category && !category) {
                category = items->category();
            }
            // Even after a match, validate every entry in the current list.
            for (auto const& value : *list) {
                auto text = value.string_ptr();
                if (!text)
                    return std::unexpected(std::move(text.error()));
                matched |= field == Field::Tag ? tags->contains(**text) : **text == *category;
            }
        }
        if (matched == blacklist)
            return false;
    }
    return true;
}

void PlayerInventory::normalize_item_(std::shared_ptr<Item>& item) {
    if (item && item->empty())
        item.reset();
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::retrieve_(InventorySlot const& slot) const {
    if (std::holds_alternative<EquipmentSlot>(slot)) {
        auto item = equipment_.find_ref(std::get<EquipmentSlot>(slot));
        return item && item->get() && !item->get()->empty() ? item->get() : std::shared_ptr<Item>();
    } else if (std::holds_alternative<BagSlot>(slot)) {
        auto const& bs = std::get<BagSlot>(slot);
        if (auto bag = bags_.find_ref(bs.bagName))
            return std::as_const(*bag->get()).at(bs.index);
    } else {
        auto const& item = std::holds_alternative<SwapSlot>(slot) ? swapSlot_ : trashSlot_;
        return item && !item->empty() ? item : std::shared_ptr<Item>();
    }

    auto json = json_from_inventory_slot(slot);
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto diagnostic = json->repr();
    if (!diagnostic)
        return std::unexpected(std::move(diagnostic.error()));
    return std::unexpected(ItemException::format("Invalid inventory slot {}", *diagnostic));
}

[[nodiscard]] std::expected<std::reference_wrapper<std::shared_ptr<Item>>, StarException>
PlayerInventory::retrieve_for_mutation_(InventorySlot const& slot) {
    auto item =
        [&]() -> std::expected<std::reference_wrapper<std::shared_ptr<Item>>, StarException> {
        if (std::holds_alternative<EquipmentSlot>(slot))
            return std::ref(equipment_[std::get<EquipmentSlot>(slot)]);
        if (std::holds_alternative<BagSlot>(slot)) {
            auto const& position = std::get<BagSlot>(slot);
            auto bag = bags_.find_ref(position.bagName);
            if (!bag) {
                auto json = json_from_inventory_slot(slot);
                if (!json)
                    return std::unexpected(std::move(json.error()));
                auto diagnostic = json->repr();
                if (!diagnostic)
                    return std::unexpected(std::move(diagnostic.error()));
                return std::unexpected(
                    ItemException::format("Invalid inventory slot {}", *diagnostic));
            }
            return bag->get()->at(position.index);
        }
        return std::ref(std::holds_alternative<SwapSlot>(slot) ? swapSlot_ : trashSlot_);
    }();
    if (!item)
        return std::unexpected(std::move(item.error()));
    normalize_item_(item->get());
    return item;
}

void PlayerInventory::swap_custom_bar_links_(InventorySlot const& a, InventorySlot const& b) {
    customBar_.for_each([&](Array2S const&, CustomBarLink& p) {
        if (p.primary == a)
            p.primary = b;
        else if (p.primary == b)
            p.primary = a;

        if (p.secondary == a)
            p.secondary = b;
        else if (p.secondary == b)
            p.secondary = a;
    });
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::auto_add_to_custom_bar_(InventorySlot slot) {
    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto config = (*configuration)->get_path("inventory.pickupToActionBar");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto enabled = config->as<bool>();
    if (!enabled)
        return std::unexpected(std::move(enabled.error()));
    if (!*enabled)
        return {};
    auto items = items_at(slot);
    if (!items)
        return std::unexpected(std::move(items.error()));
    if (*items && !(*items)->empty()) {
        auto allowed = check_inventory_filter_(*items, "autoAddToCustomBar");
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed)
            return add_to_custom_bar(std::move(slot));
    }
    return {};
}

std::optional<std::uint64_t> PlayerInventory::NetItem::pending_update() const {
    if (has_updated())
        return revision_;
    return {};
}

void PlayerInventory::NetItem::acknowledge_update(std::uint64_t revision) {
    if (revision_ == revision)
        pull_updated();
}

std::expected<void, StarException> PlayerInventory::NetItem::disable_net_interpolation() {
    if (flush_interpolated_value())
        updated();
    return {};
}

void PlayerInventory::NetItem::updated() {
    ++revision_;
    NetElementData<ItemDescriptor>::updated();
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::net_elements_need_load(bool) {
    auto validateBar = [&]() -> std::expected<void, StarException> {
        if (customBarGroupNetState_.get() >= custom_bar_groups())
            return std::unexpected(InventoryException("Invalid network custom bar group"));
        if (!action_bar_location_valid_(selectedActionBarNetState_.get()))
            return std::unexpected(InventoryException("Invalid network action bar location"));
        for (std::size_t i = 0; i < custom_bar_groups(); ++i) {
            for (std::size_t j = 0; j < custom_bar_indexes(); ++j) {
                auto const& [primary, secondary] = customBarNetState_(i, j).get();
                if ((primary && !slot_valid(*primary)) || (secondary && !slot_valid(*secondary)))
                    return std::unexpected(InventoryException("Invalid network custom bar link"));
            }
        }
        return {};
    };
    if (auto valid = validateBar(); !valid)
        return std::unexpected(std::move(valid.error()));
    auto database = root_.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    bool builtItem = false;
    using SlotRef = std::expected<std::reference_wrapper<std::shared_ptr<Item>>, StarException>;
    auto load = [&](NetItem& state,
                    std::invocable auto const& getSlot) -> std::expected<void, StarException> {
        auto revision = state.pending_update();
        if (!revision)
            return {};
        {
            auto slot = getSlot();
            if (!slot)
                return std::unexpected(std::move(slot.error()));
            auto& item = slot->get();
            if (!state.get()) {
                auto previous = std::exchange(item, {});
                state.acknowledge_update(*revision);
                return {};
            }
            if (item && item->matches(state.get(), true)) {
                auto count = state.get().count();
                if (count != item->count())
                    item->set_count(count);
                state.acknowledge_update(*revision);
                return {};
            }
        }

        // Construction can invoke scripts or logging callbacks. Don't commit
        // a superseded descriptor or hold a slot borrow across that call.
        builtItem = true;
        auto loaded = (*database)->item(state.get());
        if (state.pending_update() != revision)
            return {};
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        auto slot = getSlot();
        if (!slot)
            return std::unexpected(std::move(slot.error()));
        slot->get().swap(*loaded);
        state.acknowledge_update(*revision);
        return {};
    };
    for (auto& [slot, state] : equipmentNetState_) {
        auto result = load(state, [&]() -> SlotRef { return std::ref(equipment_[slot]); });
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto& [name, states] : bagsNetState_) {
        auto& bag = *bags_[name];
        for (std::size_t i = 0; i < states.size(); ++i) {
            auto result = load(states[i], [&] { return bag.at(i); });
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto swap = load(swapSlotNetState_, [&]() -> SlotRef { return std::ref(swapSlot_); });
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    auto trash = load(trashSlotNetState_, [&]() -> SlotRef { return std::ref(trashSlot_); });
    if (!trash)
        return std::unexpected(std::move(trash.error()));
    for (auto& [slot, state] : essentialNetState_) {
        auto result = load(state, [&]() -> SlotRef { return std::ref(essential_[slot]); });
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    if (builtItem) {
        // A callback may also have updated the wire action bar after validation.
        if (auto valid = validateBar(); !valid)
            return std::unexpected(std::move(valid.error()));
    }
    currencies_ = currenciesNetState_.get();
    customBarGroup_ = static_cast<std::uint8_t>(customBarGroupNetState_.get());
    for (std::size_t i = 0; i < customBar_.extent(0); ++i)
        for (std::size_t j = 0; j < customBar_.extent(1); ++j)
            customBar_(i, j) = customBarNetState_(i, j).get();
    selectedActionBar_ = selectedActionBarNetState_.get();
    return cleanup();
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::net_elements_need_store() {
    auto cleaned = cleanup();
    if (!cleaned)
        return std::unexpected(std::move(cleaned.error()));
    for (auto& entry : equipmentNetState_)
        entry.second.set(item_safe_descriptor(equipment_.value(entry.first)));
    for (auto& bag : bagsNetState_) {
        auto items = bags_[bag.first]->item_slots();
        for (std::size_t i = 0; i < bag.second.size(); ++i)
            bag.second[i].set(item_safe_descriptor(items[i]));
    }
    swapSlotNetState_.set(item_safe_descriptor(swapSlot_));
    trashSlotNetState_.set(item_safe_descriptor(trashSlot_));
    currenciesNetState_.set(currencies_);
    customBarGroupNetState_.set(customBarGroup_);
    for (std::size_t i = 0; i < customBar_.extent(0); ++i)
        for (std::size_t j = 0; j < customBar_.extent(1); ++j)
            customBarNetState_(i, j).set(customBar_(i, j));
    selectedActionBarNetState_.set(selectedActionBar_);
    for (auto& entry : essentialNetState_)
        entry.second.set(item_safe_descriptor(essential_.value(entry.first)));
    return {};
}

}  // namespace Star
