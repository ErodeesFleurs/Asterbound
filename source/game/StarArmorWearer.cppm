module;
import star.format;
import std;
import star.list;
import star.json;

import star.array;
import star.game_types;
import star.data_stream;
import star.bi_map;
import star.item_descriptor;
import star.strong_typedef;
import star.id_map;
import star.status_types;

import star.net_element_basic_fields;
import star.net_element_sync_group;

namespace Star {

class Root;

class Humanoid;

class ArmorItem;
class HeadArmor;
class ChestArmor;
class LegsArmor;
class BackArmor;
class ToolUserEntity;
class Item;
class World;
class EffectEmitter;
class ToolUser;
class StatusController;

class ArmorWearer : public NetElementSyncGroup {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    ArmorWearer(ConstructionKey, Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<ArmorWearer>, StarException>
    create(Root& root);

    // returns true if movement parameters changed
    [[nodiscard]] std::expected<bool, StarException> setup_humanoid(Humanoid& humanoid,
                                                                    bool forceNude);
    [[nodiscard]] std::expected<void, StarException> effects(EffectEmitter& effectEmitter) const;
    [[nodiscard]] std::expected<List<PersistentStatusEffect>, StarException>
    status_effects(bool cosmeticOnly = false) const;

    void reset();
    std::uint64_t equipment_revision() const noexcept {
        return equipmentRevision_;
    }

    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& store);

    bool set_item(std::size_t slot, std::shared_ptr<ArmorItem> item, bool visible = true);
    [[nodiscard]] ItemDescriptor item_descriptor(std::size_t slot) const;
    // Borrow only until the slot changes.
    [[nodiscard]] std::string_view item_name(std::size_t slot) const&;
    std::string_view item_name(std::size_t slot) const&& = delete;

    // Relative slots 0–11 correspond to physical slots 8–19.
    bool set_cosmetic_item(std::size_t slot, std::shared_ptr<ArmorItem> item);
private:
    Root& root_;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    struct Armor {
        std::shared_ptr<ArmorItem> item;
        bool visible = true;
        bool needsStore = true;
        NetElementData<ItemDescriptor> netState;
    };

    static constexpr std::uint8_t COSMETIC_BEGIN = 4;
    static constexpr std::uint8_t EXTRA_COSMETIC_BEGIN = 8;
    static constexpr std::uint8_t SLOT_COUNT = 20;
    static constexpr std::uint32_t ALL_SLOTS = (std::uint32_t{1} << SLOT_COUNT) - 1;
public:
    class Appearance {
        friend class ArmorWearer;

        Array<std::uint8_t, 4> wornCosmeticTypes_{};
        std::uint32_t visibleSlots_ = 0;
        std::uint32_t flippingSlots_ = 0;
        std::uint32_t pendingWearables_ = ALL_SLOTS;
        std::uint32_t changedItems_ = ALL_SLOTS;
        bool dirty_ = true;
        bool configDirty_ = true;
        Gender lastGender_{};
        Direction lastDirection_{};
        bool lastNude_ = false;
    };

    // Prepare a fresh body without changing what the live wearer has applied.
    [[nodiscard]] std::expected<Appearance, StarException>
    prepare_humanoid_replacement(Humanoid& humanoid, bool forceNude) const;
    void commit_humanoid_replacement(Appearance appearance);
private:
    [[nodiscard]] std::expected<bool, StarException>
    apply_humanoid_appearance_(Humanoid& humanoid, bool forceNude, Appearance& appearance) const;

    Array<Armor, SLOT_COUNT> armors_;
    Appearance appearance_;
    std::uint64_t equipmentRevision_ = 0;
};

// Commit armor before querying tools; failures preserve earlier category updates.
[[nodiscard]] std::expected<void, StarException>
synchronize_equipment_status_effects(ArmorWearer const& armor, ToolUser const& tools,
                                     StatusController& statusController, bool cosmeticOnly = false);

}  // namespace Star

export module star.armor_wearer;

export namespace Star {
using ::Star::ArmorItem;
using ::Star::HeadArmor;
using ::Star::ChestArmor;
using ::Star::LegsArmor;
using ::Star::BackArmor;
using ::Star::ToolUserEntity;
using ::Star::Item;
using ::Star::World;
using ::Star::EffectEmitter;
using ::Star::ArmorWearer;
using ::Star::synchronize_equipment_status_effects;
}  // namespace Star
