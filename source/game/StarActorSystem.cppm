module;
import std;
import star.format;
import star.simulation_boundary;
import star.actor_entity;
import star.actor_movement_controller;
import star.status_controller;

namespace Star {
class Entity;
class EntityRegistry;
class Monster;
class Npc;
class Player;

// One ordered turn. A preceding actor's scripts, motion and status changes
// must all be visible to the next actor, including on client-owned worlds.
class ActorSystem {
public:
    [[nodiscard]] static std::expected<void, StarException>
    update_registered(EntityRegistry const& registry, EntityHandle handle, Entity& entity, float dt,
                      std::uint64_t step);

    // Direct virtual updates have no map borrow. Keep the detached AI no-op
    // and the player's world error (or nested inspection delivery guard).
    template <typename Actor>
    requires(std::same_as<Actor, Npc> || std::same_as<Actor, Monster> ||
             std::same_as<Actor, Player>)
    [[nodiscard]] static std::expected<void, StarException> update(Actor& actor, float dt) {
        if constexpr (!std::same_as<Actor, Player>) {
            if (!actor.in_world())
                return {};
        }
        return advance_({actor.movement_controller(), actor.status_controller().component(), actor},
                        dt);
    }
private:
    struct Registration {
        EntityRegistry const& registry;
        EntityHandle handle;
    };

    // Pool rows can move across Lua callbacks. Only keep components belonging
    // to the pinned owner and the identity of this particular registration.
    struct Turn {
        ActorMovementController& movement;
        StatusController::Component status;
        float dt;
        std::optional<Registration> registration{};

        bool live(Entity const& actor) const;
        [[nodiscard]] std::expected<void, StarException> move_master() const;
        [[nodiscard]] std::expected<void, StarException> advance(Player& player) const;
    };
    struct AiTurn;
    struct PlayerTurn;

    [[nodiscard]] static std::expected<void, StarException>
    advance_(ActorEntity::Activity const& binding, float dt,
             std::optional<Registration> registration = {});
};
}  // namespace Star

export module star.actor_system;
export namespace Star {
using ::Star::ActorSystem;
}
