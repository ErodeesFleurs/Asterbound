module;
import std;
import star.type_identity;
import star.json;
import star.id_map;
import star.casting;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;
import star.movement_controller;

namespace Star {

class StatusController;
class ActorMovementController;

// A base for 'mobile' entities, which all have a MovementController.
class MobileEntity : public virtual Entity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<MobileEntity, Entity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<MobileEntity>();
    }

    virtual MovementController& movement_controller() = 0;
};
}  // namespace Star

export module star.mobile_entity;

export namespace Star {
using ::Star::StatusController;
using ::Star::ActorMovementController;
using ::Star::MobileEntity;
}  // namespace Star
