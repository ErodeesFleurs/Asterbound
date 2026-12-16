import star.memory;
import star.optional;
import star.json_extra;
import star.json;
import star.set;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.bi_map;
import star.game_types;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.small_vector;
import star.format;

import star.drawable;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.item_descriptor;
import star.asset_source;
import star.assets;
import star.configuration;
import star.root;

import star.item_database;
import star.item_bag;
import star.versioning_database;

namespace Star {

ItemBag::ItemBag(Root& root, std::size_t size) : root_(root) {
    items_.resize(size);
}

namespace {
enum class BagFormat { Descriptor, Disk };

std::expected<ItemBag, StarException> decode_bag(Root& root, Json const& store, BagFormat format) {
    auto database = root.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto entries = store.array_ptr();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    ItemBag bag(root, (*entries)->size());
    auto& slots = bag.items();
    std::size_t index = 0;
    for (auto const& entry : **entries) {
        auto item = format == BagFormat::Disk ? (*database)->disk_load(entry)
                                              : (*database)->from_json(entry);
        if (!item)
            return std::unexpected(std::move(item.error()));
        slots[index++] = std::move(*item);
    }
    return bag;
}
}  // namespace

std::expected<ItemBag, StarException> ItemBag::from_json(Root& root, Json const& store) {
    return decode_bag(root, store, BagFormat::Descriptor);
}

std::expected<ItemBag, StarException> ItemBag::load_store(Root& root, Json const& store) {
    return decode_bag(root, store, BagFormat::Disk);
}

std::expected<Json, StarException> ItemBag::to_json() const {
    JsonArray entries;
    entries.reserve(items_.size());
    for (auto const& item : items_)
        entries.push_back(item ? item->descriptor().to_json() : Json());
    return Json(std::move(entries));
}

std::expected<Json, StarException> ItemBag::disk_store() const {
    auto database = root_.get().content().get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    JsonArray entries;
    entries.reserve(items_.size());
    for (auto const& item : items_) {
        if (!item) {
            entries.push_back(Json());
            continue;
        }
        auto stored = item->descriptor().disk_store(**database);
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        entries.push_back(std::move(*stored));
    }
    return Json(std::move(entries));
}

std::size_t ItemBag::size() const {
    return items_.size();
}

std::expected<List<std::shared_ptr<Item>>, StarException> ItemBag::resize(std::size_t size) {
    List<std::shared_ptr<Item>> lost;
    while (items_.size() > size) {
        auto lastItem = std::move(items_[items_.size() - 1]);
        items_.resize(items_.size() - 1);
        auto remaining = add_items(std::move(lastItem));
        if (!remaining)
            return std::unexpected(std::move(remaining.error()));
        if (*remaining && !(*remaining)->empty())
            lost.push_back(std::move(*remaining));
    }
    items_.resize(size);
    return lost;
}

void ItemBag::clear_items() {
    std::size_t oldSize = items_.size();
    items_.clear();
    items_.resize(oldSize);
}

bool ItemBag::cleanup() const {
    bool cleanupDone = false;
    for (auto& item : items_) {
        if (item && item->empty()) {
            cleanupDone = true;
            item.reset();
        }
    }

    return cleanupDone;
}

List<std::shared_ptr<Item>>& ItemBag::items() {
    // When returning the entire item collection, need to make sure that there
    // are no empty items before returning.
    cleanup();

    return items_;
}

List<std::shared_ptr<Item>> const& ItemBag::items() const {
    cleanup();
    return items_;
}

std::span<std::shared_ptr<Item> const> ItemBag::item_slots() const {
    return items_;
}

std::expected<std::shared_ptr<Item>, StarException> ItemBag::at(std::size_t i) const {
    auto item = items_.at(i);
    if (!item)
        return std::unexpected(std::move(item.error()));
    return item->get() && !item->get()->empty() ? item->get() : std::shared_ptr<Item>();
}

std::expected<std::reference_wrapper<std::shared_ptr<Item>>, StarException>
ItemBag::at(std::size_t i) {
    auto item = items_.at(i);
    if (!item)
        return std::unexpected(std::move(item.error()));
    if (item->get() && item->get()->empty())
        item->get() = {};
    return *item;
}

List<std::shared_ptr<Item>> ItemBag::take_all() {
    cleanup();
    List<std::shared_ptr<Item>> taken;
    for (auto& item : items_) {
        if (item)
            taken.push_back(std::move(item));
    }
    return taken;
}

std::expected<void, StarException> ItemBag::set_item(std::size_t pos, std::shared_ptr<Item> item) {
    auto storedItem = at(pos);
    if (!storedItem)
        return std::unexpected(std::move(storedItem.error()));
    storedItem->get() = std::move(item);
    return {};
}

std::expected<std::shared_ptr<Item>, StarException>
ItemBag::put_items(std::size_t pos, std::shared_ptr<Item> items) {
    if (!items || items->empty())
        return std::shared_ptr<Item>();
    auto slot = at(pos);
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    auto& storedItem = slot->get();
    if (storedItem) {
        storedItem->stack_with(optional_ref(items));
        if (!items->empty())
            return items;
    } else {
        storedItem = std::move(items);
    }
    return std::shared_ptr<Item>();
}

std::expected<std::shared_ptr<Item>, StarException> ItemBag::take_items(std::size_t pos,
                                                                        std::uint64_t count) {
    auto slot = at(pos);
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    auto& storedItem = slot->get();
    if (!storedItem)
        return std::shared_ptr<Item>();
    auto taken = storedItem->take(count);
    if (!taken)
        return std::unexpected(std::move(taken.error()));
    if (storedItem->empty())
        storedItem.reset();
    return taken;
}

std::expected<std::shared_ptr<Item>, StarException>
ItemBag::swap_items(std::size_t pos, std::shared_ptr<Item> items, bool tryCombine) {
    auto slot = at(pos);
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    auto& storedItem = slot->get();

    // Empty input removes the stored stack; an empty slot adopts the input.
    if (!items || items->empty())
        return std::move(storedItem);
    if (!storedItem) {
        storedItem = std::move(items);
        return std::shared_ptr<Item>();
    }

    // Preserve the unmerged input (even when the merge exhausts it).
    if (!tryCombine || !storedItem->stack_with(optional_ref(items)))
        std::swap(storedItem, items);
    return items;
}

std::expected<bool, StarException> ItemBag::consume_items(std::size_t pos, std::uint64_t count) {
    auto slot = at(pos);
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    auto& storedItem = slot->get();
    bool consumed = false;
    if (storedItem) {
        consumed = storedItem->consume(count);
        if (storedItem->empty())
            storedItem.reset();
    }
    return consumed;
}

namespace {

template <std::ranges::input_range Descriptors>
requires std::convertible_to<std::ranges::range_reference_t<Descriptors>, ItemDescriptor const&>
bool consume_from_slots(std::span<std::shared_ptr<Item>> slots, Descriptors&& descriptors,
                        std::size_t slotCount, bool exactMatch) {
    if (slotCount > slots.size())
        return false;

    struct Deduction {
        std::size_t slot;
        std::uint64_t count;
    };
    SmallVector<Deduction, 8> deductions;
    auto excluded = slots.subspan(slotCount);
    for (ItemDescriptor const& descriptor : descriptors) {
        auto remaining = descriptor.count();
        for (std::size_t slot = 0; remaining && slot < slotCount; ++slot) {
            auto const& item = slots[slot];
            if (!item || item->empty() || !item->matches(descriptor, exactMatch) ||
                std::ranges::find(excluded, item) != excluded.end())
                continue;

            auto planned = std::ranges::find_if(deductions, [&](Deduction const& deduction) {
                return slots[deduction.slot] == item;
            });
            auto plannedCount = planned == deductions.end() ? 0 : planned->count;
            auto count = std::min(remaining, item->count() - plannedCount);
            if (!count)
                continue;
            if (planned == deductions.end())
                deductions.push_back({slot, count});
            else
                planned->count += count;
            remaining -= count;
        }
        if (remaining)
            return false;
    }

    // Each distinct stack has one deduction bounded by its unchanged count.
    // Setting the remainder preserves overfilled stacks and cannot fail.
    bool exhausted = false;
    for (auto const& [slot, count] : deductions) {
        auto& item = slots[slot];
        item->set_count(item->count() - count, true);
        exhausted |= item->empty();
    }
    if (exhausted) {
        for (std::size_t slot = 0; slot < slotCount; ++slot) {
            auto& item = slots[slot];
            if (item && item->empty())
                item.reset();
        }
    }
    return true;
}

}  // namespace

bool ItemBag::consume_items(ItemDescriptor const& descriptor, bool exactMatch) {
    return consume_from_slots(items_, std::views::single(std::cref(descriptor)), items_.size(),
                              exactMatch);
}

bool ItemBag::consume_items(std::span<ItemDescriptor const> descriptors, std::size_t slotCount,
                            bool exactMatch) {
    return consume_from_slots(items_, descriptors, slotCount, exactMatch);
}

std::uint64_t ItemBag::matching_count(ItemDescriptor const& descriptor, bool exactMatch) const {
    std::uint64_t count = 0;
    for (auto const& items : items_) {
        if (items && items->matches(descriptor, exactMatch))
            count += std::min(items->count(), std::numeric_limits<std::uint64_t>::max() - count);
    }

    return count;
}

std::uint64_t ItemBag::available(ItemDescriptor const& descriptor, bool exactMatch) const {
    auto batch = descriptor.count();
    return batch ? matching_count(descriptor, exactMatch) / batch : 0;
}

ItemBag::FitQuery::FitQuery(Item const& source, std::uint64_t max)
    : source_(source),
      remaining_(std::min(source.count(), max)) {}

std::uint64_t ItemBag::FitQuery::remaining() const {
    return remaining_;
}

bool ItemBag::FitQuery::is_filled_(Item const& target) const {
    return std::ranges::any_of(filled_, [&](std::reference_wrapper<Item const> filled) {
        return std::addressof(filled.get()) == std::addressof(target);
    });
}

bool ItemBag::FitQuery::is_vacant(Item const& target) const {
    return target.empty() && !is_filled_(target);
}

bool ItemBag::FitQuery::try_stack(Item const& target) {
    if (!remaining_ || std::addressof(target) == std::addressof(source_.get()))
        return false;
    auto capacity = target.could_stack(source_);
    if (!capacity || is_filled_(target))
        return false;

    remaining_ -= std::min(remaining_, capacity);
    if (remaining_)
        filled_.push_back(std::cref(target));
    return true;
}

namespace {

constexpr auto IGNORE_SLOT = [](std::size_t) {};

template <typename RecordSlot>
requires std::invocable<RecordSlot&, std::size_t&>
std::uint64_t unplaced_items(List<std::shared_ptr<Item>> const& slots, ItemBag::FitQuery& query,
                             bool includeVacant, RecordSlot recordSlot) {
    std::size_t firstVacant = npos;
    for (std::size_t i = 0; query.remaining() && i < slots.size(); ++i) {
        auto const& target = slots[i];
        if (!target || query.is_vacant(*target)) {
            if (firstVacant == npos)
                firstVacant = i;
        } else if (query.try_stack(*target)) {
            recordSlot(i);
        }
    }

    // Existing stacks take precedence. The legacy stack-only query counts a
    // retained zero stack if it was the first vacant slot, but not a null slot.
    if (query.remaining() && firstVacant != npos && (includeVacant || slots[firstVacant])) {
        recordSlot(firstVacant);
        return 0;
    }
    return query.remaining();
}

ItemBag::InsertResult transfer_items(List<std::shared_ptr<Item>>& slots,
                                     std::shared_ptr<Item> source, bool includeVacant) {
    if (!source || source->empty())
        return {};

    std::size_t firstVacant = npos;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        auto& target = slots[i];
        if (!target || target->empty()) {
            if (includeVacant && firstVacant == npos)
                firstVacant = i;
        } else if (target != source && target->stack_with(optional_ref(source)) &&
                   source->empty()) {
            return {};
        }
    }
    if (firstVacant != npos) {
        slots[firstVacant] = std::move(source);
        return {{}, firstVacant};
    }
    return {std::move(source), {}};
}

}  // namespace

std::uint64_t
ItemBag::items_can_fit(std::optional<std::reference_wrapper<Item const>> items) const {
    if (!items)
        return 0;
    FitQuery query(items->get(), items->get().count());
    fit_in(query);
    return items->get().count() - query.remaining();
}

void ItemBag::fit_in(FitQuery& query) const {
    query.remaining_ = unplaced_items(items_, query, true, IGNORE_SLOT);
}

std::uint64_t
ItemBag::items_can_stack(std::optional<std::reference_wrapper<Item const>> items) const {
    if (!items)
        return 0;
    FitQuery query(items->get(), items->get().count());
    return items->get().count() - unplaced_items(items_, query, false, IGNORE_SLOT);
}

auto ItemBag::items_fit_where(std::optional<std::reference_wrapper<Item const>> items,
                              std::uint64_t max) const -> ItemsFitWhereResult {
    ItemsFitWhereResult fit{};
    if (items) {
        FitQuery query(items->get(), max);
        fit.leftover = unplaced_items(items_, query, true,
                                      [&](std::size_t slot) { fit.slots.push_back(slot); });
    }
    return fit;
}

std::expected<std::shared_ptr<Item>, StarException>
ItemBag::add_items(std::shared_ptr<Item> items) {
    return insert_items(std::move(items)).leftover;
}

ItemBag::InsertResult ItemBag::insert_items(std::shared_ptr<Item> items) {
    return transfer_items(items_, std::move(items), true);
}

std::expected<std::shared_ptr<Item>, StarException>
ItemBag::stack_items(std::shared_ptr<Item> items) {
    return transfer_items(items_, std::move(items), false).leftover;
}

std::expected<void, StarException> ItemBag::condense_stacks() {
    std::size_t firstDonor = 0;
    for (std::size_t i = items_.size(); i > 0;) {
        auto& target = items_[--i];
        if (!target)
            continue;
        if (target->empty()) {
            target.reset();
            continue;
        }
        if (target->count() >= target->max_stack())
            continue;

        // Higher slots receive first; each receives from lower slots in ascending order.
        for (std::size_t j = firstDonor; j < i; ++j) {
            auto& donor = items_[j];
            if (donor) {
                if (donor != target)
                    target->stack_with(optional_ref(donor));
                if (donor->empty())
                    donor.reset();
            }
            if (j == firstDonor && !donor)
                ++firstDonor;
            if (target->count() >= target->max_stack())
                break;
        }
    }
    return {};
}

std::expected<void, StarException> ItemBag::read(DataStream& ds) {
    auto database = root_.get().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto size = ds.read_vlq_u();
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto prefix = ds.read_vlq_u();
    if (!prefix)
        return std::unexpected(std::move(prefix.error()));
    List<std::shared_ptr<Item>> slots;
    if (*prefix > *size || *size > slots.max_size())
        return std::unexpected(ItemException("Invalid item bag dimensions"));
    slots.resize(*size);
    for (std::size_t i = 0; i < *prefix; ++i) {
        auto descriptor = ds.read<ItemDescriptor>();
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        auto loaded = (*database)->load_item(*descriptor, slots[i]);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    items_ = std::move(slots);
    return {};
}

std::expected<void, StarException> ItemBag::write(DataStream& ds) const {
    auto size = ds.write_vlq_u(items_.size());
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto prefix = items_.size();
    while (prefix && (!items_[prefix - 1] || items_[prefix - 1]->empty()))
        --prefix;
    auto writtenSize = ds.write_vlq_u(prefix);
    if (!writtenSize)
        return std::unexpected(std::move(writtenSize.error()));
    for (std::size_t i = 0; i < prefix; ++i) {
        auto const& item = items_[i];
        auto written = ds.write(item && !item->empty() ? item->descriptor() : ItemDescriptor());
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    return {};
}

}  // namespace Star
