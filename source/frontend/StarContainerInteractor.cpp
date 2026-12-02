import std;
import star.optional;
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

import star.container_interactor;
import star.root;

import star.algorithm;
namespace Star {

std::expected<void, StarException>
ContainerInteractor::open_container(std::shared_ptr<ContainerEntity> containerEntity) {
    if (openContainer_ && openContainer_->in_world()) {
        auto closed = openContainer_->container_close();
        if (!closed)
            return std::unexpected(std::move(closed.error()));
    }
    openContainer_ = std::move(containerEntity);
    if (openContainer_) {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((openContainer_->in_world()));
        }
        auto opened = openContainer_->container_open();
        if (!opened) {
            openContainer_.reset();
            return std::unexpected(std::move(opened.error()));
        }
    }
    return {};
}

std::expected<void, StarException> ContainerInteractor::close_container() {
    return open_container({});
}

bool ContainerInteractor::container_open() const {
    return open_container_id() != NULL_ENTITY_ID;
}

EntityId ContainerInteractor::open_container_id() const {
    if (openContainer_ && !openContainer_->in_world())
        openContainer_ = {};

    if (openContainer_)
        return openContainer_->entity_id();

    return NULL_ENTITY_ID;
}

// Make sure to check if this is valid when you use it!
std::shared_ptr<ContainerEntity> const& ContainerInteractor::open_container() const {
    if (openContainer_ && !openContainer_->in_world())
        openContainer_ = {};

    return openContainer_;
}

std::expected<List<ContainerResult>, StarException> ContainerInteractor::pull_container_results() {
    List<ContainerResult> results;
    for (auto it = pendingResults_.begin(); it != pendingResults_.end();) {
        auto result = it->result();
        if (!result)
            return std::unexpected(std::move(result.error()));
        auto finished = it->finished();
        if (!finished)
            return std::unexpected(std::move(finished.error()));
        if (*result)
            results.push_back(std::move(**result));
        if (*finished)
            it = pendingResults_.erase(it);
        else
            ++it;
    }
    return results;
}

std::expected<void, StarException>
ContainerInteractor::swap_in_container(std::size_t slot, std::shared_ptr<Item> const& items) {
    if (auto container = open_container()) {
        auto promise = container->swap_items(slot, items);
        if (!promise)
            return std::unexpected(std::move(promise.error()));
        auto wrapped = promise->wrap(result_from_item_);
        if (!wrapped)
            return std::unexpected(std::move(wrapped.error()));
        pendingResults_.push_back(std::move(*wrapped));
    }
    return {};
}

std::expected<void, StarException>
ContainerInteractor::add_to_container(std::shared_ptr<Item> const& items) {
    if (auto container = open_container()) {
        auto promise = container->add_items(items);
        if (!promise)
            return std::unexpected(std::move(promise.error()));
        auto wrapped = promise->wrap(result_from_item_);
        if (!wrapped)
            return std::unexpected(std::move(wrapped.error()));
        pendingResults_.push_back(std::move(*wrapped));
    }
    return {};
}

std::expected<void, StarException>
ContainerInteractor::take_from_container_slot(std::size_t slot, std::size_t count) {
    if (auto container = open_container()) {
        auto promise = container->take_items(slot, count);
        if (!promise)
            return std::unexpected(std::move(promise.error()));
        auto wrapped = promise->wrap(result_from_item_);
        if (!wrapped)
            return std::unexpected(std::move(wrapped.error()));
        pendingResults_.push_back(std::move(*wrapped));
    }
    return {};
}

std::expected<void, StarException>
ContainerInteractor::apply_augment_in_container(std::size_t slot,
                                                std::shared_ptr<Item> const& augment) {
    if (auto container = open_container()) {
        auto promise = container->apply_augment(slot, augment);
        if (!promise)
            return std::unexpected(std::move(promise.error()));
        auto wrapped = promise->wrap(result_from_item_);
        if (!wrapped)
            return std::unexpected(std::move(wrapped.error()));
        pendingResults_.push_back(std::move(*wrapped));
    }
    return {};
}

std::expected<void, StarException> ContainerInteractor::burn_container() {
    if (auto container = open_container())
        return container->burn_container_contents();
    return {};
}

std::expected<void, StarException> ContainerInteractor::clear_container() {
    if (auto container = open_container()) {
        auto promise = container->clear_container();
        if (!promise)
            return std::unexpected(std::move(promise.error()));
        pendingResults_.push_back(std::move(*promise));
    }
    return {};
}

std::expected<ContainerResult, StarException>
ContainerInteractor::result_from_item_(std::shared_ptr<Item> const& item) {
    if (item)
        return ContainerResult{item};
    return ContainerResult{};
}

}  // namespace Star
