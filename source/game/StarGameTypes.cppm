module;
import star.format;
import star.bi_map;
import star.vector;
import star.math_common;
import std;

namespace Star {

enum class Direction : std::uint8_t { Left, Right };
inline constexpr auto DIRECTION_NAMES =
    sorted_enum_names(std::to_array<std::pair<Direction, std::string_view>>({
        {Direction::Left, "left"},
        {Direction::Right, "right"},
    }));

inline Direction operator-(Direction dir) {
    if (dir == Direction::Left)
        return Direction::Right;
    return Direction::Left;
}

inline int numerical_direction(std::optional<Direction> direction) {
    if (!direction)
        return 0;
    else
        return *direction == Direction::Left ? -1 : 1;
}

template <typename T>
concept direction_scalar = (std::integral<T> || std::floating_point<T>) && !std::same_as<T, bool>;

template <direction_scalar NumType>
inline std::optional<Direction> direction_of(NumType const& n) {
    if (n == 0)
        return {};
    else
        return n < 0 ? Direction::Left : Direction::Right;
}

enum class Gender : std::uint8_t { Male, Female };
inline constexpr auto GENDER_NAMES =
    sorted_enum_names(std::to_array<std::pair<Gender, std::string_view>>({
        {Gender::Male, "male"},
        {Gender::Female, "female"},
    }));

enum class FireMode : std::uint8_t { None, Primary, Alt };
inline constexpr auto FIRE_MODE_NAMES =
    sorted_enum_names(std::to_array<std::pair<FireMode, std::string_view>>({
        {FireMode::None, "none"},
        {FireMode::Primary, "primary"},
        {FireMode::Alt, "alt"},
    }));

enum class ToolHand : std::uint8_t { Primary, Alt };
inline constexpr auto TOOL_HAND_NAMES =
    sorted_enum_names(std::to_array<std::pair<ToolHand, std::string_view>>({
        {ToolHand::Primary, "primary"},
        {ToolHand::Alt, "alt"},
    }));

enum class TileLayer : std::uint8_t { Foreground, Background };
inline constexpr auto TILE_LAYER_NAMES =
    sorted_enum_names(std::to_array<std::pair<TileLayer, std::string_view>>({
        {TileLayer::Foreground, "foreground"},
        {TileLayer::Background, "background"},
    }));

enum class MoveControlType : std::uint8_t { Left, Right, Down, Up, Jump };
inline constexpr auto MOVE_CONTROL_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<MoveControlType, std::string_view>>({
        {MoveControlType::Left, "left"},
        {MoveControlType::Right, "right"},
        {MoveControlType::Down, "down"},
        {MoveControlType::Up, "up"},
        {MoveControlType::Jump, "jump"},
    }));

enum class PortraitMode { Head, Bust, Full, FullNeutral, FullNude, FullNeutralNude };
inline constexpr auto PORTRAIT_MODE_NAMES =
    sorted_enum_names(std::to_array<std::pair<PortraitMode, std::string_view>>({
        {PortraitMode::Head, "head"},
        {PortraitMode::Bust, "bust"},
        {PortraitMode::Full, "full"},
        {PortraitMode::FullNeutral, "fullneutral"},
        {PortraitMode::FullNude, "fullnude"},
        {PortraitMode::FullNeutralNude, "fullneutralnude"},
    }));

enum class Rarity { Common, Uncommon, Rare, Legendary, Essential };
inline constexpr auto RARITY_NAMES =
    sorted_enum_names(std::to_array<std::pair<Rarity, std::string_view>>({
        {Rarity::Common, "common"},
        {Rarity::Uncommon, "uncommon"},
        {Rarity::Rare, "rare"},
        {Rarity::Legendary, "legendary"},
        {Rarity::Essential, "essential"},
    }));

// Update IDs differ from the field order in WorldStart.
enum class WorldPermissionType : std::uint8_t { Build = 0, Containers = 1, Interact = 2 };

struct WorldPermissions {
    bool build = true;
    bool interact = true;
    bool containers = true;

    // Keep the three raw flags: a later revocation of Build reveals the
    // previous interaction and container policy rather than resetting it.
    constexpr bool allows(WorldPermissionType permission) const {
        return build ||
               (interact && (permission == WorldPermissionType::Interact ||
                             (permission == WorldPermissionType::Containers && containers)));
    }
};

// Transformation from tile space to pixel space.  Number of pixels in 1.0
// distance (one tile).
inline constexpr unsigned TILE_PIXELS = 8;

class GameTiming {
public:
    struct ClientSnapshot {
        float timeStep;
        float timeScale;

        [[nodiscard]] float scaled_time_step() const {
            return timeStep * timeScale;
        }
    };

    [[nodiscard]] ClientSnapshot client_snapshot() const {
        auto const bits = clientTiming_.load(std::memory_order_relaxed);
        return {std::bit_cast<float>(static_cast<std::uint32_t>(bits)),
                std::bit_cast<float>(static_cast<std::uint32_t>(bits >> 32))};
    }

    [[nodiscard]] float time_step() const {
        return client_snapshot().timeStep;
    }
    [[nodiscard]] float time_scale() const {
        return client_snapshot().timeScale;
    }

    void set_time_step(float timeStep) {
        update_client_timing_(SCALE_MASK, std::bit_cast<std::uint32_t>(timeStep));
    }

    void set_time_scale(float timeScale) {
        auto const bits = std::uint64_t{std::bit_cast<std::uint32_t>(timeScale)} << 32;
        update_client_timing_(STEP_MASK, bits);
    }

    [[nodiscard]] float server_time_step() const {
        return serverTimeStep_.load(std::memory_order_relaxed);
    }

    void set_server_time_step(float timeStep) {
        serverTimeStep_.store(timeStep, std::memory_order_relaxed);
    }
private:
    static constexpr float DEFAULT_TIME_STEP = 1.0f / 60.0f;
    static constexpr std::uint64_t STEP_MASK = 0xffff'ffff;
    static constexpr std::uint64_t SCALE_MASK = STEP_MASK << 32;

    void update_client_timing_(std::uint64_t keepMask, std::uint64_t bits) {
        auto previous = clientTiming_.load(std::memory_order_relaxed);
        while (!clientTiming_.compare_exchange_weak(previous, (previous & keepMask) | bits,
                                                    std::memory_order_relaxed,
                                                    std::memory_order_relaxed)) {}
    }

    // Low word: time step. High word: time scale. The atomic publishes just these values,
    // not any other state, so a snapshot needs only one relaxed load.
    std::atomic<std::uint64_t> clientTiming_{
        (std::uint64_t{std::bit_cast<std::uint32_t>(1.0f)} << 32) |
        std::bit_cast<std::uint32_t>(DEFAULT_TIME_STEP)};
    std::atomic<float> serverTimeStep_{DEFAULT_TIME_STEP};
};
inline constexpr float SYSTEM_WORLD_TIME_STEP = 1.0f / 20.0f;

inline constexpr std::size_t WORLD_SECTOR_SIZE = 32;

using EntityId = std::int32_t;
inline constexpr EntityId NULL_ENTITY_ID = 0;
inline constexpr EntityId MIN_SERVER_ENTITY_ID = 1;
inline constexpr EntityId MAX_SERVER_ENTITY_ID = std::numeric_limits<EntityId>::max();

// Whether this entity is controlled by it's world, or synced from a different
// world.  Does not necessarily correspond to client / server world (player is
// master on client).
enum class EntityMode { Master, Slave };

using ConnectionId = std::uint16_t;
inline constexpr ConnectionId SERVER_CONNECTION_ID = 0;
// Minimum and maximum valid client ids
inline constexpr ConnectionId MIN_CLIENT_CONNECTION_ID = 1;
inline constexpr ConnectionId MAX_CLIENT_CONNECTION_ID = 16383;
inline constexpr ConnectionId MIN_CLIENT_SUB_WORLD_CONNECTION_ID = MAX_CLIENT_CONNECTION_ID + 1;
inline constexpr ConnectionId SUB_WORLD_CONNECTION_OFFSET =
    MIN_CLIENT_SUB_WORLD_CONNECTION_ID - MIN_CLIENT_CONNECTION_ID;
inline constexpr ConnectionId MAX_CLIENT_SUB_WORLD_CONNECTION_ID =
    MAX_CLIENT_CONNECTION_ID + SUB_WORLD_CONNECTION_OFFSET;

[[nodiscard]] constexpr ConnectionId main_to_sub_world_connection_id(ConnectionId id) {
    return id + SUB_WORLD_CONNECTION_OFFSET;
}
[[nodiscard]] constexpr ConnectionId sub_world_to_main_connection_id(ConnectionId id) {
    return id - SUB_WORLD_CONNECTION_OFFSET;
}

// for client sub-world threads. indexes by *world* rather than by thread.
// this should allow the client to possibly split the subworlds to multiple threads in the future.
using ClientSubWorldId = std::uint16_t;
inline constexpr ClientSubWorldId MAIN_CLIENT_WORLD_ID = 0;
inline constexpr ClientSubWorldId MIN_CLIENT_SUB_WORLD_ID = 1;
inline constexpr ClientSubWorldId MAX_CLIENT_SUB_WORLD_ID =
    std::numeric_limits<ClientSubWorldId>::max();

template <typename T>
concept tile_coordinate = requires(T const& tile) { Vec2F(tile.floor()); };

template <tile_coordinate Vec2T>
inline Vec2F center_of_tile(Vec2T const& tile) {
    return Vec2F(tile.floor()) + Vec2F::filled(0.5);
}

using DungeonId = std::uint16_t;

inline constexpr DungeonId NO_DUNGEON_ID = 65535;
inline constexpr DungeonId SPAWN_DUNGEON_ID = 65534;
inline constexpr DungeonId BIOME_MICRO_DUNGEON_ID = 65533;
// meta dungeon signalling player built structures
inline constexpr DungeonId CONSTRUCTION_DUNGEON_ID = 65532;
// indicates a block that has been destroyed
inline constexpr DungeonId DESTROYED_BLOCK_DUNGEON_ID = 65531;

// dungeonId for zero-g areas with and without tile protection
inline constexpr DungeonId ZERO_G_DUNGEON_ID = 65525;
inline constexpr DungeonId PROTECTED_ZERO_G_DUNGEON_ID = 65524;

// The first dungeon id that is reserved for special hard-coded dungeon values.
inline constexpr DungeonId FIRST_META_DUNGEON_ID = 65520;

inline bool is_real_dungeon(DungeonId dungeon) {
    return dungeon < FIRST_META_DUNGEON_ID;
}

inline constexpr EntityId ENTITY_IDS_PER_CONNECTION = 65536;

// Inclusive bounds. Clients occupy consecutive negative blocks; lower IDs are unassigned.
[[nodiscard]] std::expected<std::pair<EntityId, EntityId>, StarException>
connection_entity_space(ConnectionId connectionId);

[[nodiscard]] std::expected<bool, StarException> entity_id_in_space(EntityId entityId,
                                                                    ConnectionId connectionId);

[[nodiscard]] constexpr std::optional<ConnectionId> connection_for_entity(EntityId entityId) {
    if (entityId > NULL_ENTITY_ID)
        return SERVER_CONNECTION_ID;
    if (entityId == NULL_ENTITY_ID ||
        entityId < -ENTITY_IDS_PER_CONNECTION * MAX_CLIENT_SUB_WORLD_CONNECTION_ID)
        return {};
    return static_cast<ConnectionId>(1 + (-(entityId + 1)) / ENTITY_IDS_PER_CONNECTION);
}

// Returns an angle in the range [-pi / 2, pi / 2], and the horizontal
// hemisphere of the angle.  The angle is specified as positive being upward
// rotation and negative being downward rotation, unless cc_rotation is true, in
// which case the angle is always positive == counter-clocwise.
std::pair<float, Direction> get_angle_side(float angle, bool ccRotation = false);

enum class TileDamageResult {
    None = 0,
    Protected = 1,
    Normal = 2,
};

}  // namespace Star

export module star.game_types;

export namespace Star {
using ::Star::Direction;
using ::Star::DIRECTION_NAMES;
using ::Star::operator-;
using ::Star::numerical_direction;
using ::Star::direction_scalar;
using ::Star::direction_of;
using ::Star::Gender;
using ::Star::GENDER_NAMES;
using ::Star::FireMode;
using ::Star::FIRE_MODE_NAMES;
using ::Star::ToolHand;
using ::Star::TOOL_HAND_NAMES;
using ::Star::TileLayer;
using ::Star::TILE_LAYER_NAMES;
using ::Star::MoveControlType;
using ::Star::MOVE_CONTROL_TYPE_NAMES;
using ::Star::PortraitMode;
using ::Star::PORTRAIT_MODE_NAMES;
using ::Star::Rarity;
using ::Star::RARITY_NAMES;
using ::Star::WorldPermissionType;
using ::Star::WorldPermissions;
using ::Star::TILE_PIXELS;
using ::Star::GameTiming;
using ::Star::SYSTEM_WORLD_TIME_STEP;
using ::Star::WORLD_SECTOR_SIZE;
using ::Star::EntityId;
using ::Star::NULL_ENTITY_ID;
using ::Star::MIN_SERVER_ENTITY_ID;
using ::Star::MAX_SERVER_ENTITY_ID;
using ::Star::EntityMode;
using ::Star::ConnectionId;
using ::Star::SERVER_CONNECTION_ID;
using ::Star::MIN_CLIENT_CONNECTION_ID;
using ::Star::MAX_CLIENT_CONNECTION_ID;
using ::Star::MIN_CLIENT_SUB_WORLD_CONNECTION_ID;
using ::Star::MAX_CLIENT_SUB_WORLD_CONNECTION_ID;
using ::Star::main_to_sub_world_connection_id;
using ::Star::ENTITY_IDS_PER_CONNECTION;
using ::Star::sub_world_to_main_connection_id;
using ::Star::ClientSubWorldId;
using ::Star::MAIN_CLIENT_WORLD_ID;
using ::Star::MIN_CLIENT_SUB_WORLD_ID;
using ::Star::MAX_CLIENT_SUB_WORLD_ID;
using ::Star::tile_coordinate;
using ::Star::center_of_tile;
using ::Star::DungeonId;
using ::Star::NO_DUNGEON_ID;
using ::Star::SPAWN_DUNGEON_ID;
using ::Star::BIOME_MICRO_DUNGEON_ID;
using ::Star::CONSTRUCTION_DUNGEON_ID;
using ::Star::DESTROYED_BLOCK_DUNGEON_ID;
using ::Star::ZERO_G_DUNGEON_ID;
using ::Star::PROTECTED_ZERO_G_DUNGEON_ID;
using ::Star::FIRST_META_DUNGEON_ID;
using ::Star::is_real_dungeon;
using ::Star::connection_entity_space;
using ::Star::entity_id_in_space;
using ::Star::connection_for_entity;
using ::Star::get_angle_side;
using ::Star::TileDamageResult;
}  // namespace Star
