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

constexpr std::size_t slot_capacity = std::size_t{1} + std::numeric_limits<std::uint8_t>::max();

std::expected<std::size_t, StarException>
bounded_integer(Json const& object, String const& key, std::size_t minimum, std::size_t maximum) {
    auto value = object.get_double(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    // Counts alone admit 256; all other representable values are slot indices.
    if (maximum == slot_capacity &&
        std::bit_cast<std::uint64_t>(*value) == std::bit_cast<std::uint64_t>(256.0))
        return slot_capacity;
    if (auto index = inventory_index(*value); index && *index >= minimum && *index <= maximum)
        return *index;
    return std::unexpected(
        InventoryException::format("{} must be an integer in [{}, {}]", key, minimum, maximum));
}

// These legacy save fields are not the action-bar tool names.
constexpr std::array<std::pair<EssentialItem, std::string_view>, essential_item_count>
    essential_save_keys{{{EssentialItem::BeamAxe, "beamAxe"},
                         {EssentialItem::WireTool, "wireTool"},
                         {EssentialItem::PaintTool, "paintTool"},
                         {EssentialItem::InspectionTool, "inspectionTool"}}};

}  // namespace

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::item_allowed_in_bag(std::shared_ptr<Item> const& items,
                                     String const& bag_type) const {
    if (!items || items->empty())
        return true;
    return check_inventory_filter(items, bag_type);
}

bool PlayerInventory::item_allowed_as_equipment(std::shared_ptr<Item> const& item,
                                                EquipmentSlot equipment_slot) {
    // any equipment slot can be empty
    if (!item || item->empty())
        return true;

    if (equipment_slot == EquipmentSlot::Head || equipment_slot == EquipmentSlot::HeadCosmetic)
        return is<HeadArmor>(item);
    else if (equipment_slot == EquipmentSlot::Chest ||
             equipment_slot == EquipmentSlot::ChestCosmetic)
        return is<ChestArmor>(item);
    else if (equipment_slot == EquipmentSlot::Legs || equipment_slot == EquipmentSlot::LegsCosmetic)
        return is<LegsArmor>(item);
    else if (equipment_slot == EquipmentSlot::Back || equipment_slot == EquipmentSlot::BackCosmetic)
        return is<BackArmor>(item);
    else
        return is<ArmorItem>(item);
}

PlayerInventory::PlayerInventory(Root& root)
    : PlayerInventory(ConstructionKey{}, root, Json(), Json()) {}

[[nodiscard]] std::expected<std::shared_ptr<PlayerInventory>, StarException>
PlayerInventory::create(Root& root) {
    return create(root, {}, {});
}

PlayerInventory::PlayerInventory(ConstructionKey, Root& root, Json inventory_config,
                                 Json currencies_config)
    : m_root(root),
      m_inventory_config(std::move(inventory_config)),
      m_currencies_config(std::move(currencies_config)),
      m_custom_bar_group(0),
      m_equipment_visibility_mask(0xFFFFFFFF) {}

[[nodiscard]] std::expected<std::shared_ptr<PlayerInventory>, StarException>
PlayerInventory::create(Root& root, Json inventory_config, Json currencies_config) {
    auto inventory =
        std::make_shared<PlayerInventory>(ConstructionKey{}, root, std::move(inventory_config),
                                          std::move(currencies_config));
    auto initialized = inventory->initialize();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return inventory;
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::initialize() {
    if (m_inventory_config.is_null()) {
        auto assets = m_root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/player.config:inventory");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto currencies = (*assets)->json("/currencies.config");
        if (!currencies)
            return std::unexpected(std::move(currencies.error()));
        m_inventory_config = std::move(*config);
        m_currencies_config = std::move(*currencies);
    }
    auto groups = bounded_integer(m_inventory_config, "customBarGroups", 1, slot_capacity);
    if (!groups)
        return std::unexpected(std::move(groups.error()));
    auto indexes = bounded_integer(m_inventory_config, "customBarIndexes", 1, slot_capacity);
    if (!indexes)
        return std::unexpected(std::move(indexes.error()));
    auto bag_config = m_inventory_config.get("itemBags");
    if (!bag_config)
        return std::unexpected(std::move(bag_config.error()));
    auto bags = bag_config->iterate_object();
    if (!bags)
        return std::unexpected(std::move(bags.error()));
    for (auto const& [name, config] : *bags) {
        if (is_reserved_bag_name(name))
            return std::unexpected(
                InventoryException::format("Reserved inventory bag name '{}'", name));
        auto priority = config.get_int("priority", 0);
        if (!priority)
            return std::unexpected(std::move(priority.error()));
        auto size = bounded_integer(config, "size", 0, slot_capacity);
        if (!size)
            return std::unexpected(std::move(size.error()));
        // Both game traversal and legacy wire registration use name order.
        m_bags[name] = std::make_shared<ItemBag>(m_root, *size);
        m_bags_net_state[name].resize(*size);
    }
    auto currencies = m_currencies_config.to_object();
    if (!currencies)
        return std::unexpected(std::move(currencies.error()));
    for (auto const& currency : *currencies)
        m_currencies[currency.first] = 0;
    auto resized = m_custom_bar.resize(*groups, *indexes);
    if (!resized)
        return std::unexpected(std::move(resized.error()));

    for (auto const& [slot, name] : equipment_slot_names) {
        auto& element = m_equipment_net_state[slot];
        if (slot > EquipmentSlot::BackCosmetic)
            element.set_compatibility_version(9);
        auto added = add_net_element(element);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }

    for (auto& bag : m_bags_net_state) {
        for (auto& element : bag.second) {
            auto added = add_net_element(element);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }
    for (std::reference_wrapper<NetElement> element :
         {std::ref<NetElement>(m_swap_slot_net_state), std::ref<NetElement>(m_trash_slot_net_state),
          std::ref<NetElement>(m_currencies_net_state),
          std::ref<NetElement>(m_custom_bar_group_net_state)}) {
        auto added = add_net_element(element.get());
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    auto net_resized = m_custom_bar_net_state.resize(*groups, *indexes);
    if (!net_resized)
        return std::unexpected(std::move(net_resized.error()));
    for (std::size_t i = 0; i < *groups; ++i) {
        for (std::size_t j = 0; j < *indexes; ++j) {
            auto added = add_net_element(m_custom_bar_net_state(i, j));
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }
    auto selected = add_net_element(m_selected_action_bar_net_state);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    for (auto const& [item, name] : essential_item_names) {
        auto added = add_net_element(m_essential_net_state[item]);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }

    return {};
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::items_at(InventorySlot const& slot) const {
    return retrieve(slot);
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::stack_with(InventorySlot const& slot, std::shared_ptr<Item> const& items) {
    if (!items || items->empty())
        return {};

    auto destination = retrieve_for_mutation(slot);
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
        normalize_item(dest);
    }

    if (items->empty())
        return {};

    return items;
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::take_slot(InventorySlot const& slot) {
    if (std::holds_alternative<SwapSlot>(slot))
        m_swap_return_slot = {};
    auto item = retrieve_for_mutation(slot);
    if (!item)
        return std::unexpected(std::move(item.error()));
    return std::exchange(item->get(), {});
}

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::exchange_items(InventorySlot const& first, InventorySlot const& second) {
    auto first_result = retrieve_for_mutation(first);
    if (!first_result)
        return std::unexpected(std::move(first_result.error()));
    auto second_result = retrieve_for_mutation(second);
    if (!second_result)
        return std::unexpected(std::move(second_result.error()));
    auto& first_items = first_result->get();
    auto& second_items = second_result->get();
    if (std::holds_alternative<BagSlot>(first)) {
        auto allowed = item_allowed_in_bag(second_items, std::get<BagSlot>(first).bag_name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (!*allowed)
            return false;
    }
    if (std::holds_alternative<BagSlot>(second)) {
        auto allowed = item_allowed_in_bag(first_items, std::get<BagSlot>(second).bag_name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (!*allowed)
            return false;
    }
    if (std::holds_alternative<EquipmentSlot>(first) &&
        (item_safe_count(second_items) > 1 ||
         !item_allowed_as_equipment(second_items, std::get<EquipmentSlot>(first))))
        return false;
    if (std::holds_alternative<EquipmentSlot>(second) &&
        (item_safe_count(first_items) > 1 ||
         !item_allowed_as_equipment(first_items, std::get<EquipmentSlot>(second))))
        return false;

    std::swap(first_items, second_items);
    swap_custom_bar_links(first, second);

    return true;
}

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::set_item(InventorySlot const& slot, std::shared_ptr<Item> const& item) {
    if (item && item->empty())
        return set_item(slot, {});

    if (auto currency_item = as<CurrencyItem>(item)) {
        auto added = add_currency(currency_item->currency_type(), currency_item->total_value());
        if (!added)
            return std::unexpected(std::move(added.error()));
        return true;
    } else if (std::holds_alternative<EquipmentSlot>(slot)) {
        if (item_allowed_as_equipment(item, std::get<EquipmentSlot>(slot))) {
            m_equipment[std::get<EquipmentSlot>(slot)] = item;
            return true;
        }
    } else if (std::holds_alternative<SwapSlot>(slot)) {
        m_swap_slot = item;
        return true;
    } else if (std::holds_alternative<TrashSlot>(slot)) {
        m_trash_slot = item;
        return true;
    } else {
        auto const& bs = std::get<BagSlot>(slot);
        auto allowed = item_allowed_in_bag(item, bs.bag_name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed) {
            auto bag = m_bags.find_ref(bs.bag_name);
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

    auto result = retrieve_for_mutation(slot);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto& item = result->get();
    if (!item)
        return false;

    bool consumed = item->consume(count);
    normalize_item(item);

    return consumed;
}

bool PlayerInventory::slot_valid(InventorySlot const& slot) const {
    if (std::holds_alternative<EquipmentSlot>(slot))
        return std::to_underlying(std::get<EquipmentSlot>(slot)) < equipment_slot_names.size();
    if (std::holds_alternative<BagSlot>(slot)) {
        auto const& bag_slot = std::get<BagSlot>(slot);
        auto bag = m_bags.find_ref(bag_slot.bag_name);
        return bag && bag_slot.index < bag->get()->size();
    }
    return true;
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::add_items(std::shared_ptr<Item> items) {
    if (!items || items->empty())
        return {};

    // First, add coins as monetary value.
    if (auto currency_item = as<CurrencyItem>(items)) {
        auto added = add_currency(currency_item->currency_type(), currency_item->total_value());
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
            m_equipment[slot] = std::move(*taken);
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

    for (auto const& [name, bag] : m_bags) {
        auto allowed = item_allowed_in_bag(items, name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (!*allowed)
            continue;

        auto inserted = bag->insert_items(std::move(items));
        if (inserted.inserted_slot) {
            auto added = auto_add_to_custom_bar(
                BagSlot{name, static_cast<std::uint8_t>(*inserted.inserted_slot)});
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

    for (auto const& [name, bag] : m_bags) {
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
        if (entries.size() <= inline_capacity) {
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

    static constexpr std::size_t inline_capacity = 8;
    SmallVector<Entry, inline_capacity> entries;
    std::optional<HashMap<ItemSlotRef, std::size_t, std::hash<ItemSlot>, std::equal_to<ItemSlot>>>
        index;
};

}  // namespace

template <std::predicate<std::shared_ptr<Item> const&> Visit>
void PlayerInventory::visit_debit_slots(Visit&& visit) const {
    // A manageable alias must not drain a stack also held as an essential item.
    SmallVector<ItemSlotRef, essential_item_count> protected_stacks;
    for (auto const& [essential, item] : m_essential) {
        if (item && item.use_count() > 1)
            protected_stacks.push_back(std::cref(item));
    }
    auto continue_after = [&](ItemSlot const& item) {
        if (!item || item->empty())
            return true;
        if (!protected_stacks.empty() && item.use_count() > 1) {
            for (auto protected_stack : protected_stacks) {
                if (protected_stack.get() == item)
                    return true;
            }
        }
        return visit(item);
    };
    for (auto const& [name, bag] : m_bags) {
        for (auto const& item : bag->item_slots()) {
            if (!continue_after(item))
                return;
        }
    }
    for (auto const& [position, item] : m_equipment) {
        if (!continue_after(item))
            return;
    }
    if (continue_after(m_swap_slot))
        continue_after(m_trash_slot);
}

struct PlayerInventory::ItemDebitPlan {
    std::uint64_t plan(PlayerInventory const& inventory, ItemDescriptor const& descriptor,
                       std::uint64_t remaining, bool exact_match) {
        if (!remaining)
            return 0;
        auto const requested = remaining;
        bool const prior_debits = !deductions.entries.empty();
        inventory.visit_debit_slots([&](ItemSlot const& item) {
            if (!item->matches(descriptor, exact_match))
                return true;
            auto const planned =
                (prior_debits || item.use_count() > 1) ? deductions.find(item) : std::nullopt;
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
        for (auto const& [name, bag] : inventory.m_bags)
            bag->cleanup();
        for (auto& [position, item] : inventory.m_equipment)
            normalize_item(item);
        normalize_item(inventory.m_swap_slot);
        normalize_item(inventory.m_trash_slot);
    }

    StackAmounts deductions;
};

std::uint64_t PlayerInventory::count_debit_items(ItemDescriptor const& descriptor, bool exact_match,
                                                 std::uint64_t limit) const {
    if (!limit)
        return 0;

    StackAmounts seen;
    std::uint64_t total = 0;
    visit_debit_slots([&](ItemSlot const& item) {
        if (item->matches(descriptor, exact_match) && seen.first_visit(item))
            total += std::min(item->count(), limit - total);
        return total < limit;
    });
    return total;
}

bool PlayerInventory::has_item(ItemDescriptor const& descriptor, bool exact_match) const {
    return count_debit_items(descriptor, exact_match, descriptor.count()) == descriptor.count();
}

std::uint64_t PlayerInventory::has_count_of_item(ItemDescriptor const& descriptor,
                                                 bool exact_match) const {
    return count_debit_items(descriptor, exact_match, std::numeric_limits<std::uint64_t>::max());
}

bool PlayerInventory::consume_items(ItemDescriptor const& descriptor, bool exact_match) {
    auto const requested = descriptor.count();
    if (!requested)
        return true;

    ItemDebitPlan plan;
    if (plan.plan(*this, descriptor, requested, exact_match) != requested)
        return false;
    if (plan.commit())
        ItemDebitPlan::clear_exhausted(*this);
    return true;
}

std::expected<bool, StarException> PlayerInventory::consume_recipe(ItemRecipe const& recipe,
                                                                   std::uint64_t batches) {
    constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
    if (!batches || recipe.output.is_empty() || batches > maximum / recipe.output.count())
        return false;

    struct CurrencyDebit {
        std::reference_wrapper<std::uint64_t> balance;
        std::uint64_t count;
    };
    SmallVector<CurrencyDebit, 4> currency_debits;
    for (auto const& [name, count] : recipe.currency_inputs) {
        if (count) {
            auto balance = m_currencies.find_ref(name);
            if (!balance || batches > balance->get() / count)
                return false;
            currency_debits.push_back({*balance, count * batches});
        }
    }

    ItemDebitPlan item_debits;
    for (auto const& input : recipe.inputs) {
        if (input.count() > maximum / batches)
            return false;
        auto const count = input.count() * batches;
        if (item_debits.plan(*this, input, count, recipe.match_input_parameters) != count)
            return false;
    }

    auto const exhausted = item_debits.commit();
    for (auto const& [balance, count] : currency_debits)
        balance.get() -= count;
    if (exhausted)
        ItemDebitPlan::clear_exhausted(*this);
    return true;
}

[[nodiscard]] std::expected<ItemDescriptor, StarException>
PlayerInventory::take_items(ItemDescriptor const& descriptor, bool take_partial, bool exact_match) {
    auto const requested = descriptor.count();
    if (!requested)
        return descriptor;

    ItemDebitPlan plan;
    auto const taken = plan.plan(*this, descriptor, requested, exact_match);
    if (!taken || (!take_partial && taken != requested))
        return {};

    auto result = descriptor.with_count(taken);
    if (plan.commit())
        ItemDebitPlan::clear_exhausted(*this);
    return result;
}

std::expected<RecipeStock, StarException> PlayerInventory::available_items() const {
    RecipeStock stock;
    StackAmounts seen;
    visit_debit_slots([&](ItemSlot const& item) {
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

std::shared_ptr<ArmorItem> PlayerInventory::equipment(EquipmentSlot slot, bool test_mask) const {
    if (test_mask && !equipment_visibility(slot))
        return {};

    auto item = m_equipment.value(slot);
    return item && !item->empty() ? as<ArmorItem>(item) : std::shared_ptr<ArmorItem>();
}

std::shared_ptr<ItemBag const> PlayerInventory::bag_contents(String const& type) const {
    auto bag = m_bags.find_ref(type);
    return bag ? bag->get() : nullptr;
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::condense_bag_stacks(String const& bag_type) {
    auto entry = m_bags.find_ref(bag_type);
    if (!entry)
        return std::unexpected(ItemException("Invalid inventory bag"));
    auto condensed = entry->get()->condense_stacks();
    if (!condensed)
        return std::unexpected(std::move(condensed.error()));
    for (std::size_t i = 0; i < m_custom_bar.extent(0); ++i) {
        for (std::size_t j = 0; j < m_custom_bar.extent(1); ++j) {
            auto& link = m_custom_bar(i, j);
            for (auto slot_ref : {std::ref(link.primary), std::ref(link.secondary)}) {
                auto& slot = slot_ref.get();
                if (slot) {
                    if (std::holds_alternative<BagSlot>(*slot) &&
                        std::get<BagSlot>(*slot).bag_name == bag_type) {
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

[[nodiscard]] std::expected<void, StarException> PlayerInventory::sort_bag(String const& bag_type) {
    auto entry = m_bags.find_ref(bag_type);
    if (!entry)
        return std::unexpected(ItemException("Invalid inventory bag"));
    auto& bag = *entry->get();
    // A bag has at most 256 slots. Sort their indices, not the owning pointers:
    // the inverse permutation also remaps both halves of every affected link.
    std::array<std::uint8_t, slot_capacity> order;
    std::array<std::uint8_t, slot_capacity> destination;
    std::array<ItemType, slot_capacity> slot_types;
    auto database = m_root.itemDatabase();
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
            slot_types[i] = types[item->name()] = *type;
        } else {
            slot_types[i] = found->second;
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
                          if (slot_types[left] != slot_types[right])
                              return slot_types[left] < slot_types[right];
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
        if (target.bag_name != bag_type)
            return;
        if (target.index >= items.size() || !items[target.index])
            slot.reset();
        else
            target.index = destination[target.index];
    };
    for (std::size_t i = 0; i < m_custom_bar.extent(0); ++i) {
        for (std::size_t j = 0; j < m_custom_bar.extent(1); ++j) {
            auto& link = m_custom_bar(i, j);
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
    normalize_item(m_swap_slot);
    if (std::holds_alternative<EquipmentSlot>(slot)) {
        if (item_allowed_as_equipment(m_swap_slot, std::get<EquipmentSlot>(slot))) {
            auto result = retrieve_for_mutation(slot);
            if (!result)
                return std::unexpected(std::move(result.error()));
            auto& equip_slot = result->get();
            if (item_safe_count(m_swap_slot) <= 1) {
                std::swap(m_swap_slot, equip_slot);
                swap_custom_bar_links(SwapSlot(), slot);
            } else if (item_safe_count(equip_slot) == 0) {
                auto taken = m_swap_slot->take(1);
                if (!taken)
                    return std::unexpected(std::move(taken.error()));
                equip_slot = std::move(*taken);
            }
        }
    } else if (std::holds_alternative<TrashSlot>(slot)) {
        normalize_item(m_trash_slot);
        std::swap(m_swap_slot, m_trash_slot);
        swap_custom_bar_links(SwapSlot(), slot);
    } else if (std::holds_alternative<BagSlot>(slot)) {
        auto const& bs = std::get<BagSlot>(slot);
        auto allowed = item_allowed_in_bag(m_swap_slot, bs.bag_name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed) {
            auto bag = m_bags.find_ref(bs.bag_name);
            if (!bag)
                return std::unexpected(ItemException("Invalid inventory bag"));
            auto swapped = bag->get()->swap_items(bs.index, m_swap_slot);
            if (!swapped)
                return std::unexpected(std::move(swapped.error()));
            m_swap_slot = std::move(*swapped);
            swap_custom_bar_links(SwapSlot(), slot);
        }
    }
    normalize_item(m_swap_slot);

    if (!m_swap_slot)
        m_swap_return_slot = {};
    else
        m_swap_return_slot = slot;
    return {};
}

[[nodiscard]] std::expected<bool, StarException> PlayerInventory::clear_swap() {
    normalize_item(m_swap_slot);
    auto try_slot = [&](InventorySlot const& slot) -> std::expected<void, StarException> {
        if (!m_swap_slot)
            return {};
        auto stacked = stack_with(slot, m_swap_slot);
        if (!stacked)
            return std::unexpected(std::move(stacked.error()));
        m_swap_slot = std::move(*stacked);
        if (!m_swap_slot)
            swap_custom_bar_links(SwapSlot(), slot);
        return {};
    };
    auto return_slot = std::exchange(m_swap_return_slot, {});
    std::optional<bool> return_bag_allowed;
    if (m_swap_slot && return_slot && !std::holds_alternative<SwapSlot>(*return_slot)) {
        if (std::holds_alternative<BagSlot>(*return_slot)) {
            auto allowed =
                item_allowed_in_bag(m_swap_slot, std::get<BagSlot>(*return_slot).bag_name);
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            return_bag_allowed = *allowed;
        }
        if (return_bag_allowed.value_or(true)) {
            auto tried = try_slot(*return_slot);
            if (!tried)
                return std::unexpected(std::move(tried.error()));
        }
    }
    for (auto slot :
         {EquipmentSlot::Head, EquipmentSlot::Chest, EquipmentSlot::Legs, EquipmentSlot::Back}) {
        auto tried = try_slot(slot);
        if (!tried)
            return std::unexpected(std::move(tried.error()));
    }
    for (auto const& [name, bag] : m_bags) {
        if (!m_swap_slot)
            break;
        if (!bag->size())
            continue;
        if (return_bag_allowed && std::get<BagSlot>(*return_slot).bag_name == name) {
            if (!*return_bag_allowed)
                continue;
        } else {
            auto allowed = item_allowed_in_bag(m_swap_slot, name);
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            if (!*allowed)
                continue;
        }

        for (std::size_t i = 0; i < bag->size() && m_swap_slot; ++i) {
            auto tried = try_slot(BagSlot{name, static_cast<std::uint8_t>(i)});
            if (!tried)
                return std::unexpected(std::move(tried.error()));
        }
    }
    return !m_swap_slot;
}

std::shared_ptr<Item> PlayerInventory::swap_slot_item() const {
    return m_swap_slot && !m_swap_slot->empty() ? m_swap_slot : std::shared_ptr<Item>();
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::set_swap_slot_item(std::shared_ptr<Item> const& items) {
    if (auto currency_item = as<CurrencyItem>(items)) {
        auto added = add_currency(currency_item->currency_type(), currency_item->total_value());
        if (!added)
            return std::unexpected(std::move(added.error()));
        m_swap_slot = {};
    } else {
        m_swap_slot = items;
        normalize_item(m_swap_slot);
        auto added = auto_add_to_custom_bar(SwapSlot());
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return {};
}

std::shared_ptr<Item> PlayerInventory::essential_item(EssentialItem essential_item) const {
    return m_essential.value(essential_item);
}

void PlayerInventory::set_essential_item(EssentialItem essential_item, std::shared_ptr<Item> item) {
    m_essential[essential_item] = std::move(item);
}

StringMap<std::uint64_t> PlayerInventory::available_currencies() const {
    return m_currencies;
}

std::uint64_t PlayerInventory::currency(String const& currency_type) const {
    return m_currencies.value(currency_type, 0);
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::add_currency(String const& currency_type, std::uint64_t amount) {
    auto assets = m_root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/currencies.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto currency = config->get(currency_type);
    if (!currency)
        return std::unexpected(std::move(currency.error()));
    auto maximum = currency->get_uint("playerMax", std::numeric_limits<std::uint64_t>::max());
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    auto& balance = m_currencies[currency_type];
    balance = std::min(balance, *maximum);
    balance += std::min(amount, *maximum - balance);
    return {};
}

bool PlayerInventory::consume_currency(String const& currency_type, std::uint64_t amount) {
    if (!amount)
        return true;
    auto balance = m_currencies.find(currency_type);
    if (balance == m_currencies.end() || balance->second < amount)
        return false;
    balance->second -= amount;
    return true;
}

[[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
PlayerInventory::custom_bar_primary_slot(std::size_t index) const {
    auto link = m_custom_bar.at(m_custom_bar_group, index);
    if (!link)
        return std::unexpected(std::move(link.error()));
    return link->get().primary;
}

[[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
PlayerInventory::custom_bar_secondary_slot(std::size_t index) const {
    auto link = m_custom_bar.at(m_custom_bar_group, index);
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
    auto link = m_custom_bar.at(m_custom_bar_group, index);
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
    auto link = m_custom_bar.at(m_custom_bar_group, index);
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
    bool primary_two_handed = false;
    if (cbl.primary) {
        auto item = items_at(*cbl.primary);
        if (!item)
            return std::unexpected(std::move(item.error()));
        primary_two_handed = item_safe_two_handed(*item);
    }
    if (cbl.primary && cbl.primary == slot && !primary_two_handed)
        std::swap(cbl.primary, cbl.secondary);
    else {
        cbl.secondary = std::move(slot);
        if (primary_two_handed)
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
    auto link = m_custom_bar.at(m_custom_bar_group, index);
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
    for (std::size_t j = 0; j < m_custom_bar.extent(1); ++j) {
        auto result = m_custom_bar.at(m_custom_bar_group, j);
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
    return m_custom_bar_group;
}

std::expected<void, StarException> PlayerInventory::set_custom_bar_group(std::uint64_t group) {
    if (group >= custom_bar_groups())
        return std::unexpected(InventoryException("Invalid custom bar group"));
    m_custom_bar_group = static_cast<std::uint8_t>(group);
    return {};
}

std::size_t PlayerInventory::custom_bar_groups() const {
    return m_custom_bar.extent(0);
}

std::size_t PlayerInventory::custom_bar_indexes() const {
    return m_custom_bar.extent(1);
}

SelectedActionBarLocation PlayerInventory::selected_action_bar_location() const {
    return m_selected_action_bar;
}

bool PlayerInventory::action_bar_location_valid(SelectedActionBarLocation const& location) const {
    if (std::holds_alternative<CustomBarIndex>(location))
        return std::get<CustomBarIndex>(location) < custom_bar_indexes();
    if (std::holds_alternative<EssentialItem>(location))
        return std::to_underlying(std::get<EssentialItem>(location)) < essential_item_count;
    return true;
}

std::expected<void, StarException>
PlayerInventory::select_action_bar_location(SelectedActionBarLocation location) {
    if (!action_bar_location_valid(location))
        return std::unexpected(InventoryException("Invalid action bar location"));
    m_selected_action_bar = location;
    return {};
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::primary_held_item() const {
    if (m_swap_slot && !m_swap_slot->empty())
        return m_swap_slot;

    if (std::holds_alternative<EssentialItem>(m_selected_action_bar))
        return m_essential.value(std::get<EssentialItem>(m_selected_action_bar));

    if (std::holds_alternative<CustomBarIndex>(m_selected_action_bar)) {
        auto link =
            m_custom_bar.at(m_custom_bar_group, std::get<CustomBarIndex>(m_selected_action_bar));
        if (!link)
            return std::unexpected(std::move(link.error()));
        if (link->get().primary)
            return retrieve(*link->get().primary);
    }

    return {};
}

std::expected<std::optional<std::reference_wrapper<InventorySlot const>>, StarException>
PlayerInventory::secondary_held_link() const {
    if ((m_swap_slot && !m_swap_slot->empty()) ||
        !std::holds_alternative<CustomBarIndex>(m_selected_action_bar))
        return {};
    auto link =
        m_custom_bar.at(m_custom_bar_group, std::get<CustomBarIndex>(m_selected_action_bar));
    if (!link)
        return std::unexpected(std::move(link.error()));
    auto const& [primary, secondary] = link->get();
    if (primary) {
        auto item = retrieve(*primary);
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
    auto link = secondary_held_link();
    if (!link)
        return std::unexpected(std::move(link.error()));
    if (*link)
        return retrieve((*link)->get());
    return {};
}

[[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
PlayerInventory::primary_held_slot() const {
    if (m_swap_slot && !m_swap_slot->empty())
        return std::optional<InventorySlot>(SwapSlot());
    if (std::holds_alternative<CustomBarIndex>(m_selected_action_bar))
        return custom_bar_primary_slot(std::get<CustomBarIndex>(m_selected_action_bar));
    return {};
}

[[nodiscard]] std::expected<std::optional<InventorySlot>, StarException>
PlayerInventory::secondary_held_slot() const {
    auto link = secondary_held_link();
    if (!link)
        return std::unexpected(std::move(link.error()));
    if (*link)
        return (*link)->get();
    return {};
}

List<std::shared_ptr<Item>> PlayerInventory::pull_overflow() {
    return std::move(m_inventory_load_overflow);
}

bool PlayerInventory::equipment_visibility(EquipmentSlot slot) const {
    return (m_equipment_visibility_mask >> static_cast<std::uint8_t>(slot)) & 0x1;
}

void PlayerInventory::set_equipment_visibility(EquipmentSlot slot, bool visible) {
    if (visible)
        m_equipment_visibility_mask |= (1 << static_cast<std::uint8_t>(slot));
    else
        m_equipment_visibility_mask &= ~(1 << static_cast<std::uint8_t>(slot));
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::load(Json const& store) {
    auto database = m_root.itemDatabase();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto load_item = [&](String const& key, std::shared_ptr<Item>& item,
                         bool optional = false) -> std::expected<void, StarException> {
        auto json = optional ? store.get(key, Json()) : store.get(key);
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto loaded = (*database)->disk_load(*json);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        item = std::move(*loaded);
        normalize_item(item);
        return {};
    };
    Map<EquipmentSlot, std::shared_ptr<Item>> equipment;
    for (auto const& [slot, name] : equipment_slot_names) {
        auto loaded = load_item(Star::format("{}Slot", name), equipment[slot], true);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    auto bags =
        store.get("itemBags").and_then([](Json const& value) { return value.iterate_object(); });
    if (!bags)
        return std::unexpected(std::move(bags.error()));
    List<std::pair<std::reference_wrapper<ItemBag>, ItemBag>> replacements;
    replacements.reserve(std::min(bags->container->size(), m_bags.size()));
    List<std::shared_ptr<Item>> overflow;
    for (auto const& [name, contents] : *bags) {
        auto loaded = ItemBag::load_store(m_root, contents);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        if (auto bag = m_bags.find_ref(name)) {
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
    std::shared_ptr<Item> swap_item, trash_item;
    auto swap = load_item("swapSlot", swap_item);
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    auto trash = load_item("trashSlot", trash_item);
    if (!trash)
        return std::unexpected(std::move(trash.error()));
    auto currencies =
        store.get("currencies").and_then([](Json const& value) { return value.iterate_object(); });
    if (!currencies)
        return std::unexpected(std::move(currencies.error()));
    StringMap<std::uint64_t> balances;
    for (auto const& [name, value] : *currencies) {
        auto count = value.to_uint();
        if (!count)
            return std::unexpected(std::move(count.error()));
        balances[name] = *count;
    }
    auto group = bounded_integer(store, "customBarGroup", 0, slot_capacity - 1);
    if (!group)
        return std::unexpected(std::move(group.error()));
    // The saved group may no longer exist after a layout change.
    auto bar_group =
        *group < custom_bar_groups() ? static_cast<std::uint8_t>(*group) : std::uint8_t{0};
    auto bar = store.get("customBar");
    if (!bar)
        return std::unexpected(std::move(bar.error()));
    MultiArray<CustomBarLink, 2> custom_bar(m_custom_bar.extents());
    for (std::size_t i = 0; i < custom_bar.extent(0); ++i) {
        auto row = bar->get(i, JsonArray());
        if (!row)
            return std::unexpected(std::move(row.error()));
        for (std::size_t j = 0; j < custom_bar.extent(1); ++j) {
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
                (hand == 0 ? custom_bar(i, j).primary : custom_bar(i, j).secondary) =
                    std::move(link);
            }
        }
    }
    auto selected = store.get("selectedActionBar");
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto location = json_to_selected_action_bar_location(*selected);
    if (!location)
        return std::unexpected(std::move(location.error()));
    auto selection = action_bar_location_valid(*location) ? *location : SelectedActionBarLocation{};
    Map<EssentialItem, std::shared_ptr<Item>> essential;
    for (auto const& [item, key] : essential_save_keys) {
        auto loaded = load_item(key, essential[item]);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    auto visibility = store.opt_uint("equipmentVisibilityMask");
    if (!visibility)
        return std::unexpected(std::move(visibility.error()));

    // Commit only after all fallible decoding. Bags omitted by older saves keep
    // their contents; replaced bags keep the identity borrowed by consumers.
    for (auto& [live, loaded] : replacements)
        std::swap(live.get(), loaded);
    std::swap(m_equipment, equipment);
    m_swap_slot.swap(swap_item);
    m_trash_slot.swap(trash_item);
    std::swap(m_essential, essential);
    m_currencies = std::move(balances);
    m_custom_bar_group = bar_group;
    m_custom_bar = std::move(custom_bar);
    m_selected_action_bar = selection;
    std::swap(m_inventory_load_overflow, overflow);
    m_equipment_visibility_mask = static_cast<unsigned>(visibility->value_or(0xFFFFFFFF));
    return {};
}

[[nodiscard]] std::expected<Json, StarException> PlayerInventory::store() const {
    auto database = m_root.itemDatabase();
    if (!database)
        return std::unexpected(std::move(database.error()));
    JsonArray bar;
    for (std::size_t i = 0; i < m_custom_bar.extent(0); ++i) {
        JsonArray row;
        for (std::size_t j = 0; j < m_custom_bar.extent(1); ++j) {
            auto const& link = m_custom_bar(i, j);
            JsonArray hands;
            for (auto slot_ref : {std::cref(link.primary), std::cref(link.secondary)}) {
                auto const& slot = slot_ref.get();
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
    for (auto const& bag : m_bags) {
        auto encoded = bag.second->disk_store();
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        bags[bag.first] = std::move(*encoded);
    }
    JsonObject currencies;
    for (auto const& currency : m_currencies)
        currencies[currency.first] = currency.second;
    auto selected = json_from_selected_action_bar_location(m_selected_action_bar);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    JsonObject data{{"itemBags", std::move(bags)},
                    {"currencies", std::move(currencies)},
                    {"customBarGroup", m_custom_bar_group},
                    {"customBar", std::move(bar)},
                    {"selectedActionBar", std::move(*selected)},
                    {"equipmentVisibilityMask", m_equipment_visibility_mask}};
    auto save_item = [&](String const& key,
                         std::shared_ptr<Item> const& item) -> std::expected<void, StarException> {
        auto encoded = (*database)->disk_store(item);
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        data[key] = std::move(*encoded);
        return {};
    };
    auto swap = save_item("swapSlot", m_swap_slot);
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    auto trash = save_item("trashSlot", m_trash_slot);
    if (!trash)
        return std::unexpected(std::move(trash.error()));
    for (auto const& [item, key] : essential_save_keys) {
        auto saved = save_item(key, m_essential.value(item));
        if (!saved)
            return std::unexpected(std::move(saved.error()));
    }
    for (auto const& equipment : m_equipment) {
        if (equipment.first <= EquipmentSlot::BackCosmetic || equipment.second) {
            auto name = enum_name<equipment_slot_names>(equipment.first);
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto saved = save_item(Star::format("{}Slot", *name), equipment.second);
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
        normalize_item(item);
        if (!item)
            return {};
        auto result = function(slot, item);
        normalize_item(item);
        return result;
    };
    for (auto& item : m_equipment) {
        auto result = visit(item.first, item.second);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& bag : m_bags) {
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
            normalize_item(current);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto swap = visit(SwapSlot(), m_swap_slot);
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    return visit(TrashSlot(), m_trash_slot);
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
    for (auto const& item : m_equipment) {
        auto result = visit(item.first, item.second);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& bag : m_bags) {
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
    auto swap = visit(SwapSlot(), m_swap_slot);
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    return visit(TrashSlot(), m_trash_slot);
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
    visit_debit_slots([&](ItemSlot const& item) {
        if (seen.first_visit(item)) {
            auto& count = summary[item->name()];
            count += std::min(item->count(), std::numeric_limits<std::uint64_t>::max() - count);
        }
        return true;
    });
    return summary;
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::cleanup() {
    for (auto const& bag : m_bags)
        bag.second->cleanup();
    for (auto& item : m_equipment)
        normalize_item(item.second);
    normalize_item(m_swap_slot);
    normalize_item(m_trash_slot);
    for (std::size_t i = 0; i < m_custom_bar.extent(0); ++i) {
        for (std::size_t j = 0; j < m_custom_bar.extent(1); ++j) {
            auto& link = m_custom_bar(i, j);
            std::shared_ptr<Item> primary, secondary;
            if (link.primary) {
                auto item = retrieve(*link.primary);
                if (!item)
                    return std::unexpected(std::move(item.error()));
                primary = *item;
            }
            if (link.secondary) {
                auto item = retrieve(*link.secondary);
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
    m_player = player;
}

[[nodiscard]] std::expected<std::reference_wrapper<PlayerInventory const>, StarException>
PlayerInventory::blank_inventory() const {
    if (!m_blank_inventory) {
        auto blank = create(m_root, m_inventory_config, m_currencies_config);
        if (!blank)
            return std::unexpected(std::move(blank.error()));
        m_blank_inventory = std::move(*blank);
    }
    return std::cref(*m_blank_inventory);
}

[[nodiscard]] std::expected<void, StarException>
PlayerInventory::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    if (m_player && !m_player->get().isMaster() && !rules.is_admin()) {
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
    if (m_player && !m_player->get().isMaster() && !rules.is_admin()) {
        auto blank = blank_inventory();
        if (!blank)
            return std::unexpected(std::move(blank.error()));
        return blank->get().write_net_delta(ds, version, rules);
    }
    return NetElementSyncGroup::write_net_delta(ds, version, rules);
}

[[nodiscard]] std::expected<bool, StarException>
PlayerInventory::check_inventory_filter(std::shared_ptr<Item> const& items,
                                        String const& filter_name) const {
    using Filter = std::optional<std::reference_wrapper<Json const>>;
    auto select_filter = [&](Json const& filters) -> std::expected<Filter, StarException> {
        auto named = filters.find(filter_name);
        if (!named || (*named && (*named)->get().is_type(Json::Type::Object)))
            return named;
        return filters.find("default");
    };

    // Read the live parameters (merged with the item's config) each time.
    auto filters = items->instance_value("inventoryFilters");
    if (!filters)
        return std::unexpected(std::move(filters.error()));
    auto selected = filters->is_type(Json::Type::Object) ? select_filter(*filters)
                                                         : std::expected<Filter, StarException>{};
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    if (!*selected || !(*selected)->get().is_type(Json::Type::Object)) {
        auto assets = m_root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        filters = (*assets)->json("/player.config:inventoryFilters");
        if (!filters)
            return std::unexpected(std::move(filters.error()));
        selected = select_filter(*filters);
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
    std::optional<std::string_view> type_name;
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
            auto loaded = m_root.itemDatabase();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            database = std::move(*loaded);
        }

        bool matched = false;
        if (field == Field::Type) {
            if (!type_name) {
                auto type = database->item_type(items->name());
                if (!type)
                    return std::unexpected(std::move(type.error()));
                auto name = enum_name<item_type_names>(*type);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                type_name = *name;
            }
            // Type lists historically ignore non-string entries.
            matched = std::ranges::any_of(*list, [&](Json const& value) {
                return value.is_type(Json::Type::String) && **value.string_ptr() == *type_name;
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

void PlayerInventory::normalize_item(std::shared_ptr<Item>& item) {
    if (item && item->empty())
        item.reset();
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
PlayerInventory::retrieve(InventorySlot const& slot) const {
    if (std::holds_alternative<EquipmentSlot>(slot)) {
        auto item = m_equipment.find_ref(std::get<EquipmentSlot>(slot));
        return item && item->get() && !item->get()->empty() ? item->get() : std::shared_ptr<Item>();
    } else if (std::holds_alternative<BagSlot>(slot)) {
        auto const& bs = std::get<BagSlot>(slot);
        if (auto bag = m_bags.find_ref(bs.bag_name))
            return std::as_const(*bag->get()).at(bs.index);
    } else {
        auto const& item = std::holds_alternative<SwapSlot>(slot) ? m_swap_slot : m_trash_slot;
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
PlayerInventory::retrieve_for_mutation(InventorySlot const& slot) {
    auto item =
        [&]() -> std::expected<std::reference_wrapper<std::shared_ptr<Item>>, StarException> {
        if (std::holds_alternative<EquipmentSlot>(slot))
            return std::ref(m_equipment[std::get<EquipmentSlot>(slot)]);
        if (std::holds_alternative<BagSlot>(slot)) {
            auto const& position = std::get<BagSlot>(slot);
            auto bag = m_bags.find_ref(position.bag_name);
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
        return std::ref(std::holds_alternative<SwapSlot>(slot) ? m_swap_slot : m_trash_slot);
    }();
    if (!item)
        return std::unexpected(std::move(item.error()));
    normalize_item(item->get());
    return item;
}

void PlayerInventory::swap_custom_bar_links(InventorySlot const& a, InventorySlot const& b) {
    m_custom_bar.for_each([&](Array2S const&, CustomBarLink& p) {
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
PlayerInventory::auto_add_to_custom_bar(InventorySlot slot) {
    auto configuration = m_root.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto config = (*configuration)->get_path("inventory.pickupToActionBar");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto enabled = config->to_bool();
    if (!enabled)
        return std::unexpected(std::move(enabled.error()));
    if (!*enabled)
        return {};
    auto items = items_at(slot);
    if (!items)
        return std::unexpected(std::move(items.error()));
    if (*items && !(*items)->empty()) {
        auto allowed = check_inventory_filter(*items, "autoAddToCustomBar");
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed)
            return add_to_custom_bar(std::move(slot));
    }
    return {};
}

std::optional<std::uint64_t> PlayerInventory::NetItem::pending_update() const {
    if (has_updated())
        return m_revision;
    return {};
}

void PlayerInventory::NetItem::acknowledge_update(std::uint64_t revision) {
    if (m_revision == revision)
        pull_updated();
}

std::expected<void, StarException> PlayerInventory::NetItem::disable_net_interpolation() {
    if (flush_interpolated_value())
        updated();
    return {};
}

void PlayerInventory::NetItem::updated() {
    ++m_revision;
    NetElementData<ItemDescriptor>::updated();
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::net_elements_need_load(bool) {
    auto validate_bar = [&]() -> std::expected<void, StarException> {
        if (m_custom_bar_group_net_state.get() >= custom_bar_groups())
            return std::unexpected(InventoryException("Invalid network custom bar group"));
        if (!action_bar_location_valid(m_selected_action_bar_net_state.get()))
            return std::unexpected(InventoryException("Invalid network action bar location"));
        for (std::size_t i = 0; i < custom_bar_groups(); ++i) {
            for (std::size_t j = 0; j < custom_bar_indexes(); ++j) {
                auto const& [primary, secondary] = m_custom_bar_net_state(i, j).get();
                if ((primary && !slot_valid(*primary)) || (secondary && !slot_valid(*secondary)))
                    return std::unexpected(InventoryException("Invalid network custom bar link"));
            }
        }
        return {};
    };
    if (auto valid = validate_bar(); !valid)
        return std::unexpected(std::move(valid.error()));
    auto database = m_root.itemDatabase();
    if (!database)
        return std::unexpected(std::move(database.error()));
    bool built_item = false;
    using SlotRef = std::expected<std::reference_wrapper<std::shared_ptr<Item>>, StarException>;
    auto load = [&](NetItem& state,
                    std::invocable auto const& get_slot) -> std::expected<void, StarException> {
        auto revision = state.pending_update();
        if (!revision)
            return {};
        {
            auto slot = get_slot();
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
        built_item = true;
        auto loaded = (*database)->item(state.get());
        if (state.pending_update() != revision)
            return {};
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        auto slot = get_slot();
        if (!slot)
            return std::unexpected(std::move(slot.error()));
        slot->get().swap(*loaded);
        state.acknowledge_update(*revision);
        return {};
    };
    for (auto& [slot, state] : m_equipment_net_state) {
        auto result = load(state, [&]() -> SlotRef { return std::ref(m_equipment[slot]); });
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto& [name, states] : m_bags_net_state) {
        auto& bag = *m_bags[name];
        for (std::size_t i = 0; i < states.size(); ++i) {
            auto result = load(states[i], [&] { return bag.at(i); });
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto swap = load(m_swap_slot_net_state, [&]() -> SlotRef { return std::ref(m_swap_slot); });
    if (!swap)
        return std::unexpected(std::move(swap.error()));
    auto trash = load(m_trash_slot_net_state, [&]() -> SlotRef { return std::ref(m_trash_slot); });
    if (!trash)
        return std::unexpected(std::move(trash.error()));
    for (auto& [slot, state] : m_essential_net_state) {
        auto result = load(state, [&]() -> SlotRef { return std::ref(m_essential[slot]); });
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    if (built_item) {
        // A callback may also have updated the wire action bar after validation.
        if (auto valid = validate_bar(); !valid)
            return std::unexpected(std::move(valid.error()));
    }
    m_currencies = m_currencies_net_state.get();
    m_custom_bar_group = static_cast<std::uint8_t>(m_custom_bar_group_net_state.get());
    for (std::size_t i = 0; i < m_custom_bar.extent(0); ++i)
        for (std::size_t j = 0; j < m_custom_bar.extent(1); ++j)
            m_custom_bar(i, j) = m_custom_bar_net_state(i, j).get();
    m_selected_action_bar = m_selected_action_bar_net_state.get();
    return cleanup();
}

[[nodiscard]] std::expected<void, StarException> PlayerInventory::net_elements_need_store() {
    auto cleaned = cleanup();
    if (!cleaned)
        return std::unexpected(std::move(cleaned.error()));
    for (auto& entry : m_equipment_net_state)
        entry.second.set(item_safe_descriptor(m_equipment.value(entry.first)));
    for (auto& bag : m_bags_net_state) {
        auto items = m_bags[bag.first]->item_slots();
        for (std::size_t i = 0; i < bag.second.size(); ++i)
            bag.second[i].set(item_safe_descriptor(items[i]));
    }
    m_swap_slot_net_state.set(item_safe_descriptor(m_swap_slot));
    m_trash_slot_net_state.set(item_safe_descriptor(m_trash_slot));
    m_currencies_net_state.set(m_currencies);
    m_custom_bar_group_net_state.set(m_custom_bar_group);
    for (std::size_t i = 0; i < m_custom_bar.extent(0); ++i)
        for (std::size_t j = 0; j < m_custom_bar.extent(1); ++j)
            m_custom_bar_net_state(i, j).set(m_custom_bar(i, j));
    m_selected_action_bar_net_state.set(m_selected_action_bar);
    for (auto& entry : m_essential_net_state)
        entry.second.set(item_safe_descriptor(m_essential.value(entry.first)));
    return {};
}

}  // namespace Star
