module;
import std;
import star.type_identity;
import star.json;
import star.id_map;
import star.game_types;
import star.bi_map;
import star.a_star;
import star.casting;
import star.data_stream;
import star.strong_typedef;
import star.list;
import star.rpc_promise;

import star.mobile_entity;
import star.actor_movement_controller;

namespace Star {

class StatusController;
class ActorMovementController;

class Player;
class Npc;
class Monster;
class ActorEntity : public virtual MobileEntity {
public:
    // The registry owns the entity. Copy this binding, not the dense row,
    // before calling scripts that may add or remove other actors.
    struct Activity {
        using Owner = std::variant<std::reference_wrapper<Player>, std::reference_wrapper<Npc>,
                                   std::reference_wrapper<Monster>>;
        Owner owner;
        std::reference_wrapper<ActorMovementController::MotionIntent const> intent;
    };

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ActorEntity, MobileEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ActorEntity>();
    }

    // Successfully constructed actors always own both controllers.
    ActorMovementController& movement_controller() override = 0;
    virtual StatusController& status_controller() = 0;
};
}  // namespace Star

export module star.actor_entity;

export namespace Star {
using ::Star::StatusController;
using ::Star::ActorMovementController;
using ::Star::ActorEntity;
}  // namespace Star
