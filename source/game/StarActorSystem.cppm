module;
import std;
import star.format;
import star.performance;
import star.actor_movement_controller;
import star.status_controller;
import star.monster;
import star.npc;

namespace Star {

// One ordered turn, never a world-wide decision barrier. A preceding actor's
// scripts, motion and status changes must all be visible to the next actor.
class ActorSystem {
public:
    template <typename Actor, typename Live>
    [[nodiscard]] static std::expected<void, StarException>
    tick_master(Actor& actor, ActorMovementController& movement, StatusController::Component status,
                float dt, Live live) {
        movement.set_timestep(dt);
        // Lua producers replay their own ActorIntent even between decisions.
        // Don't skip message delivery or clear/re-sample the merged controls.
        if constexpr (std::same_as<Actor, Monster>) {
            bool const checkDeath = !actor.knockedOut_;
            if (auto result = actor.decide_(dt); !result || !live())
                return result;
            if (checkDeath) {
                auto dying = actor.should_die();
                if (!dying)
                    return std::unexpected(std::move(dying.error()));
                if (!live())
                    return {};
                if (*dying) {
                    if (auto result = actor.knockout(); !result || !live())
                        return result;
                }
            }
        } else {
            if (auto result = actor.decide_(dt); !result || !live())
                return result;
            if (auto result = actor.prepare_motion_(); !result || !live())
                return result;
        }

        // Movement consumes the live intent (including path receipts and
        // suppression), then status and the host's post-motion reactions run.
        {
            performance::Span motion(performance::Metric::ActorMotion);
            if (auto result = movement.tick_master(dt); !result || !live())
                return result;
        }
        if (auto result = status.tick_master(dt); !result || !live())
            return result;
        return actor.finish_master_(dt);
    }
};
}  // namespace Star

export module star.actor_system;
export namespace Star {
using ::Star::ActorSystem;
}
