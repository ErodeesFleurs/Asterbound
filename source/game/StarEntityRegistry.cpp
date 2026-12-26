import std;
import star.entity;
import star.entity_registry;
import star.format;
import star.game_types;
import star.motion_storage;
import star.simulation_boundary;

namespace Star {

std::expected<std::reference_wrapper<EntityRegistry::Slot>, StarException>
EntityRegistry::insert_(EntityId id, std::shared_ptr<Entity> owner) {
    auto index = free_;
    if (index == NONE) {
        if (slots_.size() == NONE)
            return std::unexpected(StarException("Entity slot space exhausted"));
        index = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
    } else {
        free_ = slots_[index].next;
    }
    static constinit std::atomic<std::uint64_t> nextGeneration{1};
    auto generation = nextGeneration.fetch_add(1, std::memory_order_relaxed);
    if (!generation)
        std::terminate();
    auto& slot = slots_[index];
    slot.handle = {id, index, generation};
    slot.owner = std::move(owner);
    ++liveCount_;
    return std::ref(slot);
}

std::shared_ptr<Entity> EntityRegistry::retire_(Slot& slot) {
    auto index = slot.handle.slot;
    motion_.release_(slot.handle);
    slot.handle = {};
    slot.native = std::monostate{};
    --liveCount_;
    ++retiringCount_;
    if (borrowDepth_) {
        slot.next = std::exchange(retired_, index);
        return slot.owner;
    }
    auto owner = std::move(slot.owner);
    recycle_(index);
    return owner;
}

void EntityRegistry::recycle_(std::uint32_t index) const {
    auto& slot = slots_[index];
    // A component destructor may re-enter and create another pool. Do not
    // retain vector iterators, or make the slot reusable until all rows are gone.
    for (auto i = pools_.size(); i != 0; --i)
        pools_[i - 1]->erase_slot(index);
    --retiringCount_;
    auto release = std::move(slot.owner);
    slot.next = std::exchange(free_, index);
}

void EntityRegistry::end_borrow_() const {
    if (--borrowDepth_)
        return;
    while (retired_ != NONE) {
        auto index = retired_;
        retired_ = slots_[index].next;
        recycle_(index);
    }
}

}  // namespace Star
