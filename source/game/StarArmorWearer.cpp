import std;
import star.armor_wearer;
import star.armors;
import star.array;
import star.casting;
import star.data_stream;
import star.effect_emitter;
import star.format;
import star.game_types;
import star.humanoid;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.json;
import star.list;
import star.net_element_basic_fields;
import star.optional;
import star.root;
import star.versioning_database;
import star.set;
import star.status_controller;
import star.status_types;
import star.string;
import star.tool_user;

namespace Star {

namespace {
constexpr auto SLOT_KEYS = std::to_array<std::string_view>(
    {"headItem",         "chestItem",         "legsItem",         "backItem",
     "headCosmeticItem", "chestCosmeticItem", "legsCosmeticItem", "backCosmeticItem",
     "cosmetic1Item",    "cosmetic2Item",     "cosmetic3Item",    "cosmetic4Item",
     "cosmetic5Item",    "cosmetic6Item",     "cosmetic7Item",    "cosmetic8Item",
     "cosmetic9Item",    "cosmetic10Item",    "cosmetic11Item",   "cosmetic12Item"});
}

ArmorWearer::ArmorWearer(ConstructionKey, Root& root) : root_(root) {}

std::expected<std::shared_ptr<ArmorWearer>, StarException> ArmorWearer::create(Root& root) {
    static_assert(SLOT_KEYS.size() == SLOT_COUNT);
    auto wearer = std::make_shared<ArmorWearer>(ConstructionKey{}, root);
    for (std::size_t i = 0; i != wearer->armors_.size(); ++i) {
        auto& armor = wearer->armors_[i];
        if (i >= EXTRA_COSMETIC_BEGIN)
            armor.netState.set_compatibility_version(9);
        auto added = wearer->add_net_element(armor.netState);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return wearer;
}

std::expected<bool, StarException> ArmorWearer::setup_humanoid(Humanoid& humanoid, bool forceNude) {
    return apply_humanoid_appearance_(humanoid, forceNude, appearance_);
}

std::expected<ArmorWearer::Appearance, StarException>
ArmorWearer::prepare_humanoid_replacement(Humanoid& humanoid, bool forceNude) const {
    Appearance appearance;
    appearance.pendingWearables_ = 0;  // Fresh bodies have no wearable slots to clear.
    if (auto applied = apply_humanoid_appearance_(humanoid, forceNude, appearance); !applied)
        return std::unexpected(std::move(applied.error()));
    return appearance;
}

void ArmorWearer::commit_humanoid_replacement(Appearance appearance) {
    appearance_ = appearance;
}

std::expected<bool, StarException>
ArmorWearer::apply_humanoid_appearance_(Humanoid& humanoid, bool forceNude,
                                        Appearance& appearance) const {
    if (appearance.dirty_) {
        // Cosmetic blockers are counted even when force_nude hides their own wearable.
        appearance.wornCosmeticTypes_.fill(0);
        for (std::uint8_t i = COSMETIC_BEGIN; i != SLOT_COUNT; ++i) {
            auto const& armor = armors_[i];
            if (armor.visible && armor.item && armor.item->visible(i >= EXTRA_COSMETIC_BEGIN))
                for (auto type : armor.item->armor_types_to_hide())
                    ++appearance.wornCosmeticTypes_[static_cast<std::uint8_t>(type)];
        }
    }

    if (appearance.dirty_ || appearance.lastNude_ != forceNude) {
        auto previousSlots = appearance.visibleSlots_;
        appearance.visibleSlots_ = 0;
        appearance.flippingSlots_ = 0;
        for (std::uint8_t i = 0; i != SLOT_COUNT; ++i) {
            auto const& armor = armors_[i];
            auto const& item = armor.item;
            if (armor.visible && item && item->visible(i >= EXTRA_COSMETIC_BEGIN) &&
                (!forceNude || item->bypass_nude()) &&
                (i >= COSMETIC_BEGIN ||
                 !appearance.wornCosmeticTypes_[static_cast<std::uint8_t>(item->armor_type())])) {
                auto bit = std::uint32_t{1} << i;
                appearance.visibleSlots_ |= bit;
                if (item->flipping())
                    appearance.flippingSlots_ |= bit;
                if (appearance.changedItems_ & bit) {
                    appearance.pendingWearables_ |= bit;
                    appearance.configDirty_ = true;
                }
            }
        }
        auto changedSlots = previousSlots ^ appearance.visibleSlots_;
        appearance.pendingWearables_ |= changedSlots;
        appearance.configDirty_ |= changedSlots != 0;
        appearance.lastNude_ = forceNude;
        appearance.changedItems_ = 0;
        appearance.dirty_ = false;
    }

    auto gender = humanoid.identity().gender;
    if (gender != appearance.lastGender_) {
        appearance.pendingWearables_ |= appearance.visibleSlots_;
        appearance.lastGender_ = gender;
    }
    auto direction = humanoid.facing_direction();
    if (direction != appearance.lastDirection_) {
        appearance.pendingWearables_ |= appearance.flippingSlots_;
        appearance.lastDirection_ = direction;
    }

    while (appearance.pendingWearables_) {
        auto slot = static_cast<std::uint8_t>(std::countr_zero(appearance.pendingWearables_));
        std::expected<void, StarException> applied;
        if (appearance.visibleSlots_ & (std::uint32_t{1} << slot)) {
            auto const& item = *armors_[slot].item;
            if (auto head = as_ref<HeadArmor>(item))
                applied = humanoid.set_wearable_from_head(slot, head->get(), gender);
            else if (auto chest = as_ref<ChestArmor>(item))
                applied = humanoid.set_wearable_from_chest(slot, chest->get(), gender);
            else if (auto legs = as_ref<LegsArmor>(item))
                applied = humanoid.set_wearable_from_legs(slot, legs->get(), gender);
            else if (auto back = as_ref<BackArmor>(item))
                applied = humanoid.set_wearable_from_back(slot, back->get(), gender);
        } else {
            applied = humanoid.remove_wearable(slot);
        }
        if (!applied)
            return std::unexpected(std::move(applied.error()));
        appearance.pendingWearables_ &= appearance.pendingWearables_ - 1;
    }

    if (!appearance.configDirty_)
        return false;
    bool bodyHidden = false;
    Json mergedConfig;
    for (auto slots = appearance.visibleSlots_; slots; slots &= slots - 1) {
        auto const& item = *armors_[std::countr_zero(slots)].item;
        bodyHidden |= item.hide_body();
        auto config = item.instance_value("humanoidConfig");
        if (!config)
            return std::unexpected(std::move(config.error()));
        if (config->is_type(Json::Type::Object))
            mergedConfig = mergedConfig ? json_merge(mergedConfig, *config) : std::move(*config);
    }
    auto loaded = humanoid.load_config(std::move(mergedConfig), bodyHidden);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    appearance.configDirty_ = false;
    return *loaded;
}

std::expected<void, StarException> ArmorWearer::effects(EffectEmitter& effectEmitter) const {
    static constexpr std::array<std::string_view, 4> POSITIONS{"headArmor", "chestArmor",
                                                               "legsArmor", "backArmor"};
    std::array<StringSet, POSITIONS.size()> groups;
    for (std::size_t i = 0; i != armors_.size(); ++i) {
        auto const& armor = armors_[i];
        if (!armor.visible || !armor.item)
            continue;
        auto item = armor.item;
        auto type = std::to_underlying(item->armor_type());
        if (i < COSMETIC_BEGIN && type < groups.size() && appearance_.wornCosmeticTypes_[type] != 0)
            continue;
        auto sources = item->effect_sources();
        if (!sources)
            return std::unexpected(std::move(sources.error()));
        if (type >= groups.size() || sources->empty())
            continue;
        auto& group = groups[type];
        if (group.empty())
            group = std::move(*sources);
        else
            group.insert_range(*sources);
    }

    // Do not emit a partial tick if a later item's virtual query fails.
    for (std::size_t i = 0; i != groups.size(); ++i)
        if (!groups[i].empty())
            effectEmitter.add_effect_sources(POSITIONS[i], std::move(groups[i]));
    return {};
}

void ArmorWearer::reset() {
    ++equipmentRevision_;
    for (auto& armor : armors_) {
        armor.item.reset();
        armor.needsStore = true;
    }
    appearance_ = {};
}

std::expected<Json, StarException> ArmorWearer::disk_store() const {
    JsonObject res;
    std::size_t first = 0;
    while (first != armors_.size() && !armors_[first].item)
        ++first;
    if (first == armors_.size())
        return res;
    auto versioning = root_.content().get<VersioningDatabase>();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    for (std::size_t i = first; i != armors_.size(); ++i) {
        auto const& armor = armors_[i];
        if (!armor.item)
            continue;
        auto stored = armor.item->descriptor().disk_store(**versioning);
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        res[String(SLOT_KEYS[i])] = std::move(*stored);
    }
    return res;
}

std::expected<void, StarException> ArmorWearer::disk_load(Json const& store) {
    auto database = root_.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    for (std::size_t i = 0; i != armors_.size(); ++i) {
        auto entry = store.find(SLOT_KEYS[i]);
        if (!entry)
            return std::unexpected(std::move(entry.error()));
        if (!*entry)
            continue;
        auto loaded = (*database)->disk_load((*entry)->get());
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        if (auto item = as<ArmorItem>(std::move(*loaded)))
            set_item(i, std::move(item));
    }
    return {};
}

std::expected<List<PersistentStatusEffect>, StarException>
ArmorWearer::status_effects(bool cosmeticOnly) const {
    List<PersistentStatusEffect> result;
    for (std::size_t i = 0; i != armors_.size(); ++i) {
        auto const& item = armors_[i].item;
        if (!item)
            continue;
        if (!cosmeticOnly && (i < COSMETIC_BEGIN || item->status_effects_in_cosmetic_slot())) {
            auto effects = item->status_effects();
            if (!effects)
                return std::unexpected(std::move(effects.error()));
            if (result.empty())
                result = std::move(*effects);
            else
                result.append_range(std::move(*effects));
        }
        if (appearance_.visibleSlots_ & (std::uint32_t{1} << i))
            result.append_range(item->cosmetic_status_effects());
    }
    return result;
}

std::expected<void, StarException>
synchronize_equipment_status_effects(ArmorWearer const& armor, ToolUser const& tools,
                                     StatusController& statusController, bool cosmeticOnly) {
    auto armorEffects = armor.status_effects(cosmeticOnly);
    if (!armorEffects)
        return std::unexpected(std::move(armorEffects.error()));
    if (auto result = statusController.set_persistent_effects("armor", *armorEffects); !result)
        return std::unexpected(std::move(result.error()));

    auto toolEffects = tools.status_effects();
    if (!toolEffects)
        return std::unexpected(std::move(toolEffects.error()));
    return statusController.set_persistent_effects("tools", *toolEffects);
}

bool ArmorWearer::set_item(std::size_t slot, std::shared_ptr<ArmorItem> item, bool visible) {
    if (slot >= armors_.size())
        return false;
    auto& armor = armors_[slot];

    if (armor.item == item && armor.visible == visible)
        return false;

    ++equipmentRevision_;
    // Follow instance replacement even for an equivalent descriptor. A refresh
    // with that same instance must not keep reopening a broken visual every tick.
    bool const appearanceChanged =
        armor.visible != visible || !Item::items_equal(optional_ref(armor.item), optional_ref(item));
    armor.item = std::move(item);
    if (!appearanceChanged)
        return false;
    armor.visible = visible;
    armor.needsStore = true;
    appearance_.changedItems_ |= std::uint32_t{1} << slot;
    appearance_.dirty_ = true;
    return true;
}

ItemDescriptor ArmorWearer::item_descriptor(std::size_t slot) const {
    if (slot < armors_.size() && armors_[slot].item)
        return armors_[slot].item->descriptor();
    return {};
}

std::string_view ArmorWearer::item_name(std::size_t slot) const& {
    if (slot < armors_.size() && armors_[slot].item)
        return armors_[slot].item->name_ref().utf8();
    return {};
}

bool ArmorWearer::set_cosmetic_item(std::size_t slot, std::shared_ptr<ArmorItem> item) {
    if (slot >= SLOT_COUNT - EXTRA_COSMETIC_BEGIN)
        return false;
    return set_item(EXTRA_COSMETIC_BEGIN + slot, std::move(item), true);
}

std::expected<void, StarException> ArmorWearer::net_elements_need_load(bool) {
    auto database = root_.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    for (std::size_t slot = 0; slot != armors_.size(); ++slot) {
        auto& armor = armors_[slot];
        if (!armor.netState.pull_updated())
            continue;
        auto loaded = (*database)->load_item(armor.netState.get(), armor.item);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        if (*loaded) {
            ++equipmentRevision_;
            armor.needsStore = true;
            appearance_.changedItems_ |= std::uint32_t{1} << slot;
            appearance_.dirty_ = true;
        }
    }
    return {};
}

std::expected<void, StarException> ArmorWearer::net_elements_need_store() {
    for (auto& armor : armors_) {
        if (armor.needsStore) {
            armor.netState.set(armor.visible && armor.item ? armor.item->descriptor()
                                                           : ItemDescriptor());
            armor.needsStore = false;
        }
    }
    return {};
}

}  // namespace Star
