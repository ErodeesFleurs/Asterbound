module;
import star.format;

import star.vector;
import star.game_types;
import star.world_geometry;
import std;
import star.list;
import star.map;
import star.data_stream;
import star.wiring;

namespace Star {

class WireEntity;
class WorldStorage;

// Borrow the pager for one scan. Wiring must not prolong storage lifetime
// or defer rollback after an unsuccessful world shutdown.
class WireProcessor : public WireCoordinator {
public:
    [[nodiscard]] std::expected<void, StarException> process(WorldStorage& storage);

    [[nodiscard]] std::expected<bool, StarException>
    read_input_connection(WireConnection const& connection) override;
private:
    struct WireEntityState {
        std::reference_wrapper<WireEntity> wireEntity;
        List<bool> outputStates;
        bool networkLoaded;
    };

    struct Scan;

    StableHashMap<Vec2I, WireEntityState> workingWireEntities_;
};

}  // namespace Star

export module star.wire_processor;

export namespace Star {
using ::Star::WireProcessor;
using ::Star::WireEntity;
using ::Star::WorldStorage;
using ::Star::WireDirection;
using ::Star::other_wire_direction;
using ::Star::WireNode;
using ::Star::WireConnection;
using ::Star::WireCoordinator;
using ::Star::WireConnector;
}  // namespace Star
