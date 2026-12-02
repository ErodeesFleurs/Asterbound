module;
import std;
import star.format;
import star.json;
import star.id_map;
import star.game_types;
import star.casting;
import star.data_stream;
import star.strong_typedef;
import star.bi_map;
import star.list;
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
import star.container_entity;

namespace Star {

using ContainerResult = List<std::shared_ptr<Item>>;

class ContainerInteractor {
public:
    ContainerInteractor() = default;

    [[nodiscard]] std::expected<void, StarException>
    open_container(std::shared_ptr<ContainerEntity> containerEntity);
    [[nodiscard]] std::expected<void, StarException> close_container();

    bool container_open() const;

    // Returns null_entity_id if no container is open
    EntityId open_container_id() const;

    // This does not perform any checks; make sure to check if it is valid if you use it!
    std::shared_ptr<ContainerEntity> const& open_container() const;

    [[nodiscard]] std::expected<List<ContainerResult>, StarException> pull_container_results();
    bool has_pending_results() const noexcept {
        return !pendingResults_.empty();
    }

    [[nodiscard]] std::expected<void, StarException>
    swap_in_container(std::size_t slot, std::shared_ptr<Item> const& items);
    [[nodiscard]] std::expected<void, StarException>
    add_to_container(std::shared_ptr<Item> const& items);
    [[nodiscard]] std::expected<void, StarException> take_from_container_slot(std::size_t slot,
                                                                              std::size_t count);
    [[nodiscard]] std::expected<void, StarException>
    apply_augment_in_container(std::size_t slot, std::shared_ptr<Item> const& augment);

    [[nodiscard]] std::expected<void, StarException> burn_container();
    [[nodiscard]] std::expected<void, StarException> clear_container();
private:
    [[nodiscard]] static std::expected<ContainerResult, StarException>
    result_from_item_(std::shared_ptr<Item> const& items);

    mutable std::shared_ptr<ContainerEntity> openContainer_;
    List<RpcPromise<ContainerResult>> pendingResults_;
};

}  // namespace Star

export module star.container_interactor;

export namespace Star {
using ::Star::ContainerInteractor;
using ::Star::ContainerResult;
}  // namespace Star
