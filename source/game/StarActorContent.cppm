export module star.actor_content;

import star.fault_isolation;
import star.format;
import star.item;
import star.map;
import star.monster_database;
import star.networked_animator;
import star.npc_database;

export namespace Star {

// Only for a candidate being prepared off-world, never for entity registration.
[[nodiscard]] inline bool recoverable_actor_content_error(StarException const& error) noexcept {
    return recoverable_content_error<MonsterException, NpcException, NetworkedAnimatorException,
                                     MapException, ItemException>(error);
}

}  // namespace Star
