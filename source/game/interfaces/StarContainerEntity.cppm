module;
import std;
import star.format;
import star.type_identity;
import star.memory;
import star.string;
import star.json;
import star.id_map;
import star.game_types;
import star.casting;
import star.data_stream;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.set;
import star.small_vector;
import star.rpc_promise;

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

namespace Star {

class Item;
class ItemBag;

struct FuelContribution {
    std::uint64_t consumed{};
    std::uint64_t added{};
};

[[nodiscard]] constexpr FuelContribution fuel_contribution(std::uint64_t remaining,
                                                            std::uint64_t perItem,
                                                            std::uint64_t count) {
    if (!remaining || !perItem || !count)
        return {};
    auto const needed = 1 + (remaining - 1) / perItem;
    if (count >= needed)
        return {needed, remaining};
    // A short stack's entire product is strictly less than remaining.
    return {count, count * perItem};
}

[[nodiscard]] std::expected<std::uint64_t, StarException> fuel_value(Json const& value);

// One scan of stable bag slots. Aliases refer to one physical fuel stack.
class FuelStacks {
public:
    [[nodiscard]] bool insert(std::shared_ptr<Item> const& slot);
    bool insert(std::shared_ptr<Item> const&&) = delete;
private:
    using Slot = std::shared_ptr<Item>;
    using SlotRef = std::reference_wrapper<Slot const>;
    SmallVector<SlotRef, 8> slots_;
    std::optional<HashSet<SlotRef, std::hash<Slot>, std::equal_to<Slot>>> index_;
};

// All container methods may be called on both master and slave entities.
class ContainerEntity : public virtual TileEntity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ContainerEntity, TileEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ContainerEntity>();
    }

    std::size_t container_size() const;
    List<std::shared_ptr<Item>> container_items() const;

    [[nodiscard]] virtual std::expected<Json, StarException> container_gui_config() const = 0;
    [[nodiscard]] virtual std::expected<String, StarException> container_description() const = 0;
    [[nodiscard]] virtual std::expected<String, StarException> container_sub_title() const = 0;
    [[nodiscard]] virtual std::expected<ItemDescriptor, StarException> icon_item() const = 0;

    virtual std::shared_ptr<ItemBag const> item_bag() const = 0;

    [[nodiscard]] virtual std::expected<void, StarException> container_open() = 0;
    [[nodiscard]] virtual std::expected<void, StarException> container_close() = 0;

    [[nodiscard]] virtual std::expected<void, StarException> start_crafting() = 0;
    [[nodiscard]] virtual std::expected<void, StarException> stop_crafting() = 0;
    virtual bool is_crafting() const = 0;
    virtual float crafting_progress() const = 0;

    [[nodiscard]] virtual std::expected<void, StarException> burn_container_contents() = 0;

    [[nodiscard]] virtual std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    add_items(std::shared_ptr<Item> const& items) = 0;
    [[nodiscard]] virtual std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    put_items(std::size_t slot, std::shared_ptr<Item> const& items) = 0;
    [[nodiscard]] virtual std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    take_items(std::size_t slot, std::size_t count = npos) = 0;
    [[nodiscard]] virtual std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    swap_items(std::size_t slot, std::shared_ptr<Item> const& items, bool tryCombine = true) = 0;
    [[nodiscard]] virtual std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    apply_augment(std::size_t slot, std::shared_ptr<Item> const& augment) = 0;
    [[nodiscard]] virtual std::expected<RpcPromise<bool>, StarException>
    consume_items(ItemDescriptor const& descriptor) = 0;
    [[nodiscard]] virtual std::expected<RpcPromise<bool>, StarException>
    consume_items(std::size_t slot, std::size_t count) = 0;
    [[nodiscard]] virtual std::expected<RpcPromise<List<std::shared_ptr<Item>>>, StarException>
    clear_container() = 0;
};

}  // namespace Star

export module star.container_entity;

export namespace Star {
using ::Star::Item;
using ::Star::ItemBag;
using ::Star::FuelContribution;
using ::Star::fuel_contribution;
using ::Star::fuel_value;
using ::Star::FuelStacks;
using ::Star::ContainerEntity;
}  // namespace Star
