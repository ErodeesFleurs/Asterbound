module;
import std;
import star.format;
import star.simulation_boundary;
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
    [[nodiscard]] static std::expected<void, StarException> update(Npc& npc, float dt);
    [[nodiscard]] static std::expected<void, StarException> update(Monster& monster, float dt);
    [[nodiscard]] static std::expected<void, StarException> update(Player& player, float dt);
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
};
}  // namespace Star

export module star.actor_system;
export namespace Star {
using ::Star::ActorSystem;
}
