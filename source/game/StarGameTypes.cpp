import std;
import star.math_common;
import star.format;
import star.game_types;

namespace Star {

std::expected<std::pair<EntityId, EntityId>, StarException>
connection_entity_space(ConnectionId connectionId) {
    if (connectionId == SERVER_CONNECTION_ID) {
        return std::pair{MIN_SERVER_ENTITY_ID, MAX_SERVER_ENTITY_ID};
    }
    if (connectionId > MAX_CLIENT_SUB_WORLD_CONNECTION_ID)
        return std::unexpected(
            StarException::format("Invalid connection id in connection_entity_space({})",
                                  connectionId));
    EntityId first = -ENTITY_IDS_PER_CONNECTION * connectionId;
    return std::pair{first, first + (ENTITY_IDS_PER_CONNECTION - 1)};
}

std::expected<bool, StarException> entity_id_in_space(EntityId entityId,
                                                      ConnectionId connectionId) {
    if (connectionId > MAX_CLIENT_SUB_WORLD_CONNECTION_ID)
        return std::unexpected(
            StarException::format("Invalid connection id in entity_id_in_space({})", connectionId));
    return connection_for_entity(entityId) == connectionId;
}

std::pair<float, Direction> get_angle_side(float angle, bool ccRotation) {
    angle = normalize_angle(angle);
    Direction direction = Direction::Right;
    if (angle > std::numbers::pi / 2) {
        direction = Direction::Left;
        angle = std::numbers::pi - angle;
    } else if (angle < -std::numbers::pi / 2) {
        direction = Direction::Left;
        angle = -std::numbers::pi - angle;
    }

    if (direction == Direction::Left && ccRotation)
        angle *= -1;

    return std::make_pair(angle, direction);
}

}  // namespace Star
