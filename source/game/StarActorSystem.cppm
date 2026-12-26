module;
import std;
import star.format;
import star.simulation_boundary;

namespace Star {
class Entity;
class EntityRegistry;
class Monster;
class Npc;

// One ordered turn. A preceding actor's scripts, motion and status changes
// must all be visible to the next actor, including on client-owned worlds.
class ActorSystem {
public:
    [[nodiscard]] static std::expected<void, StarException>
    update_registered(EntityRegistry const& registry, EntityHandle handle, Entity& entity, float dt,
                      std::uint64_t step);
    [[nodiscard]] static std::expected<void, StarException> update(Npc& npc, float dt);
    [[nodiscard]] static std::expected<void, StarException> update(Monster& monster, float dt);
private:
    struct Turn;
};
}  // namespace Star

export module star.actor_system;
export namespace Star {
using ::Star::ActorSystem;
}
