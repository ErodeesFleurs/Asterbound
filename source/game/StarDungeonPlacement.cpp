import std;
import star.dungeon_placement;
import star.format;
import star.game_types;
import star.liquid_types;
import star.tile_sector_array;
import star.vector;
import star.world_server;
import star.world_template;
import star.world_tiles;

namespace Star {
DungeonPlacementMap::DungeonPlacementMap(WorldServer const& world)
    : world_(world),
      tiles_(*world.worldState_.tiles),
      width_(static_cast<int>(tiles_.size()[0])) {}

std::expected<bool, StarException> DungeonPlacementMap::occupied(Vec2I position, TileLayer layer) {
    auto [column, bit] = cell_(position);
    auto& mask = layer == TileLayer::Foreground ? column.occupiedFront : column.occupiedBack;
    if (!(mask.known & bit)) {
        auto result = world_.tile_is_occupied(position, layer);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            mask.value |= bit;
        mask.known |= bit;
    }
    return bool(mask.value & bit);
}

bool DungeonPlacementMap::protected_tile(Vec2I position) {
    auto [column, bit] = cell_(position);
    auto& mask = column.protection;
    if (!(mask.known & bit)) {
        if (world_.is_tile_protected(position))
            mask.value |= bit;
        mask.known |= bit;
    }
    return mask.value & bit;
}

std::expected<bool, StarException> dungeon_ocean_at(WorldTemplate const& world, Vec2I position) {
    auto block = world.block_info(position[0], position[1]);
    if (!block)
        return std::unexpected(std::move(block.error()));
    return block->oceanLiquid != EMPTY_LIQUID_ID && position[1] < block->oceanLiquidLevel;
}

std::expected<bool, StarException> DungeonPlacementMap::check_liquid(Vec2I position) {
    // Only successful, pure template samples can be reused. The ordered
    // placement check owns error reporting for any speculative lane.
    auto [column, bit] = cell_(position);
    auto& mask = column.ocean;
    if (!(mask.known & bit)) {
        auto result = dungeon_ocean_at(*world_.worldState_.worldTemplate, position);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            mask.value |= bit;
        mask.known |= bit;
    }
    return bool(mask.value & bit);
}
}  // namespace Star
