module;
import std;
import star.format;
import star.game_types;
import star.material_types;
import star.tile_sector_array;
import star.vector;
import star.world_tiles;

namespace Star {
class WorldServer;
class WorldTemplate;
[[nodiscard]] std::expected<bool, StarException> dungeon_ocean_at(WorldTemplate const& world,
                                                                  Vec2I position);

// One read-only search window. Invalidate before reusing after a draw, load
// or script callback. No sector borrows escape a single probe.
class DungeonPlacementMap {
    using Word = std::uint32_t;
    static_assert(WORLD_SECTOR_SIZE == std::numeric_limits<Word>::digits);
    struct Mask {
        Word known, value;
    };
    struct Column {
        Word sampled, foreground, background, dungeon;
        Mask protection, ocean, occupiedFront, occupiedBack;
    };
    struct Sector {
        Vec2U key;
        Word columns = 0;
        std::array<Column, WORLD_SECTOR_SIZE> data;
    };
    struct Cell {
        Column& column;
        Word bit;
    };

    WorldServer const& world_;
    ServerTileSectorArray const& tiles_;
    int width_;
    // Direct mapped 2x2 working set. Larger or off-map parts evict slots,
    // never alias them. Only initialize columns actually probed.
    std::array<Sector, 4> sectors_;

    Cell cell_(Vec2I position) {
        auto x = position.x();
        if (static_cast<unsigned>(x) >= static_cast<unsigned>(width_) && width_) {
            x %= width_;
            if (x < 0)
                x += width_;
        }
        auto const ux = static_cast<unsigned>(x);
        auto const uy = static_cast<unsigned>(position.y());
        Vec2U key{unsigned(ux / WORLD_SECTOR_SIZE), unsigned(uy / WORLD_SECTOR_SIZE)};
        auto& sector = sectors_[(key[0] & 1) + 2 * (key[1] & 1)];
        if (!sector.columns || sector.key != key) {
            sector.key = key;
            sector.columns = 0;
        }
        auto index = ux % WORLD_SECTOR_SIZE;
        auto& column = sector.data[index];
        Word columnBit = Word{1} << index;
        if (!(sector.columns & columnBit)) {
            column = {};
            sector.columns |= columnBit;
        }
        return {column, Word{1} << (uy % WORLD_SECTOR_SIZE)};
    }

    void record_(Column& column, Word bit, Vec2I position) {
        auto const& tile = tiles_.tile(position);
        auto solid = [](MaterialId material) {
            return material != EMPTY_MATERIAL_ID && material != NULL_MATERIAL_ID;
        };
        if (solid(tile.foreground))
            column.foreground |= bit;
        if (solid(tile.background))
            column.background |= bit;
        if (tile.dungeonId != NO_DUNGEON_ID)
            column.dungeon |= bit;
        column.sampled |= bit;
    }

    Cell sample_(Vec2I position) {
        auto cell = cell_(position);
        if (!(cell.column.sampled & cell.bit))
            record_(cell.column, cell.bit, position);
        return cell;
    }
public:
    explicit DungeonPlacementMap(WorldServer const& world);
    DungeonPlacementMap(DungeonPlacementMap const&) = delete;
    void invalidate() {
        for (auto& sector : sectors_)
            sector.columns = 0;
    }

    struct Rows {
        Word foreground{}, background{}, dungeon{};
    };

    // Bit i corresponds to first + (0, i). Only requested positions need to
    // fit and only those bits of the result are meaningful.
    [[nodiscard]] Rows rows(Vec2I first, Word active) {
        return *rows(first, active, nullptr);
    }

    // Generation may have only a partial border. Materialize each new probe
    // before recording its bits; a warm column doesn't call back at all.
    template <typename Prepare>
    [[nodiscard]] std::expected<Rows, StarException>
    rows(Vec2I first, Word active, Prepare&& prepare) {
        Rows result;
        while (active) {
            int lane = std::countr_zero(active);
            auto position = first + Vec2I{0, lane};
            auto [column, bit] = cell_(position);
            int row = std::countr_zero(bit);
            Word local = (active >> lane) << row;
            for (Word missing = local & ~column.sampled; missing; missing &= missing - 1) {
                int index = std::countr_zero(missing);
                auto const probe = position + Vec2I{0, index - row};
                if constexpr (!std::same_as<Prepare, std::nullptr_t>) {
                    if (auto ready = prepare(probe); !ready)
                        return std::unexpected(std::move(ready.error()));
                }
                record_(column, Word{1} << index, probe);
            }
            result.foreground |= (column.foreground >> row) << lane;
            result.background |= (column.background >> row) << lane;
            result.dungeon |= (column.dungeon >> row) << lane;
            active &= ~((local >> row) << lane);
        }
        return result;
    }

    [[nodiscard]] std::expected<bool, StarException> other_dungeon_present(Vec2I position) {
        auto [column, bit] = sample_(position);
        return bool(column.dungeon & bit);
    }
    [[nodiscard]] std::expected<bool, StarException> check_solid(Vec2I position, TileLayer layer) {
        auto [column, bit] = sample_(position);
        auto bits = layer == TileLayer::Foreground ? column.foreground : column.background;
        return bool(bits & bit);
    }
    [[nodiscard]] std::expected<bool, StarException> check_open(Vec2I position, TileLayer layer) {
        return !*check_solid(position, layer);
    }
    // Entity occupancy and protection are not material or dungeon-ID predicates.
    [[nodiscard]] std::expected<bool, StarException> occupied(Vec2I position, TileLayer layer);
    [[nodiscard]] bool protected_tile(Vec2I position);
    [[nodiscard]] std::expected<bool, StarException> check_liquid(Vec2I position);
};
}  // namespace Star

export module star.dungeon_placement;
export namespace Star {
using ::Star::DungeonPlacementMap;
using ::Star::dungeon_ocean_at;
}  // namespace Star
