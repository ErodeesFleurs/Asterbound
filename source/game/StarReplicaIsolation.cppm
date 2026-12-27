export module star.replica_isolation;

import std;
import star.byte_array;
import star.data_stream;
import star.entity;
import star.fault_isolation;
import star.format;
import star.io_device;
import star.item;
import star.map;
import star.monster_database;
import star.net_compatibility;
import star.networked_animator;
import star.npc_database;
import star.object_database;
import star.plant;
import star.player_factory;
import star.projectile_database;
import star.vehicle_database;

export namespace Star {

// Only while decoding one already-framed replica, never the packet stream,
// acquiring a service or registering an entity. Generic IO errors include
// net group index/baseline mismatches and must still terminate the stream.
[[nodiscard]] inline bool recoverable_replica_error(StarException const& error) noexcept {
    return recoverable_content_error<EofException, DataStreamException, MapException, ItemException,
                                     MonsterException, NpcException, NetworkedAnimatorException,
                                     ObjectException, PlantException, PlayerException,
                                     ProjectileDatabaseException, VehicleDatabaseException>(error);
}

// All EntityFactory wire types use NetElementTop: write_net_state(0) begins
// with a true byte, including legacy peers. A blank heartbeat or sparse delta
// is meaningful only after that first full record.
[[nodiscard]] inline std::expected<void, StarException>
read_replica_baseline(Entity& entity, ByteArray const& state, NetCompatibilityRules rules) {
    if (state.empty() || !state[0])
        return std::unexpected(DataStreamException("EntityCreate requires a full net state"));
    return entity.read_net_state(state, 0.0f, rules);
}

}  // namespace Star
