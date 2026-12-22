import std;
import star.format;
import star.math_common;
import star.set;
import star.small_vector;
import star.string;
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

import star.item_bag;

namespace Star {

std::expected<std::uint64_t, StarException> fuel_value(Json const& value) {
    // JSON allows signed integers to wrap and fractional negatives to truncate to zero.
    if (value.is_type(Json::Type::Int)) {
        auto const amount = *value.as<std::int64_t>();
        if (amount < 0)
            return std::unexpected(JsonException("Fuel cannot be negative"));
        return static_cast<std::uint64_t>(amount);
    }
    if (value.is_type(Json::Type::Float)) {
        auto const amount = *value.as<double>();
        if (!is_finite(amount) || amount < 0)
            return std::unexpected(JsonException("Fuel must be finite and nonnegative"));
    }
    return value.as<std::uint64_t>();
}

bool FuelStacks::insert(std::shared_ptr<Item> const& slot) {
    if (slot.use_count() == 1)
        return true;
    if (!index_) {
        for (auto prior : slots_) {
            if (prior.get() == slot)
                return false;
        }
        if (slots_.size() < slots_.capacity()) {
            slots_.push_back(std::cref(slot));
            return true;
        }
        index_.emplace(slots_.begin(), slots_.end());
    }
    return index_->add(std::cref(slot));
}

std::size_t ContainerEntity::container_size() const {
    return item_bag()->size();
}

List<std::shared_ptr<Item>> ContainerEntity::container_items() const {
    return item_bag()->items();
}

}  // namespace Star
