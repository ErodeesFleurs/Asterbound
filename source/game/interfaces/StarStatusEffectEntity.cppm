module;
import std;
import star.format;
import star.type_identity;
import star.list;
import star.json;
import star.id_map;
import star.casting;
import star.data_stream;
import star.game_types;
import star.poly;
import star.strong_typedef;
import star.bi_map;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;

namespace Star {

class StatusEffectEntity : public virtual Entity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<StatusEffectEntity, Entity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<StatusEffectEntity>();
    }

    // Fixed for a registration. Dynamic providers stay eligible even while empty.
    virtual bool can_apply_status_effects() const {
        return true;
    }
    [[nodiscard]] virtual std::expected<List<PersistentStatusEffect>, StarException>
    status_effects() const = 0;
    virtual PolyF status_effect_area() const = 0;
};

}  // namespace Star

export module star.status_effect_entity;

export namespace Star {
using ::Star::StatusEffectEntity;
}
