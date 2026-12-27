module;

import std;
import star.format;
import star.map;
import star.world_geometry;
import star.vector;
import star.game_types;
import star.liquid_types;
import star.list;
import star.collision_block;

import star.spawn_type_database;

import star.rect;
namespace Star {

class Entity;

class SpawnerFacade {
public:
    virtual ~SpawnerFacade() = default;

    virtual WorldGeometry geometry() const = 0;
    // Should return false if the given region is not ready yet for spawning
    [[nodiscard]]
    virtual std::expected<bool, StarException> signal_region(RectF const& region) const = 0;

    [[nodiscard]]
    virtual std::expected<bool, StarException> is_free_space(RectF const& area) const = 0;
    [[nodiscard]]
    virtual std::expected<CollisionKind, StarException> collision(Vec2I const& position) const = 0;
    [[nodiscard]]
    virtual std::expected<bool, StarException> is_background_empty(Vec2I const& position) const = 0;
    virtual LiquidLevel liquid_level(Vec2I const& position) const = 0;
    [[nodiscard]]
    virtual std::expected<bool, StarException> spawning_prohibited(RectF const& area) const = 0;

    virtual std::uint64_t spawn_seed() const = 0;
    [[nodiscard]]
    virtual std::expected<std::shared_ptr<SpawnProfile const>, StarException>
    spawn_profile(Vec2F const& position) const = 0;
    virtual float day_level() const = 0;
    [[nodiscard]]
    virtual std::expected<float, StarException> threat_level() const = 0;

    // May return null_entity_id if spawning fails for some reason.
    [[nodiscard]]
    virtual std::expected<EntityId, StarException>
    spawn_entity(std::shared_ptr<Entity> entity) const = 0;
    virtual std::shared_ptr<Entity> get_entity(EntityId entityId) const = 0;
    [[nodiscard]]
    virtual std::expected<void, StarException> despawn_entity(EntityId entityId) = 0;
};

class Root;
class Spawner {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    struct SpawnerSettings {
        unsigned spawnCellSize;
        unsigned spawnCellMinimumEmptyTiles;
        unsigned spawnCellMinimumLiquidTiles;
        unsigned spawnCellMinimumNearSurfaceTiles;
        unsigned spawnCellMinimumNearCeilingTiles;
        unsigned spawnCellMinimumAirTiles;
        unsigned spawnCellMinimumExposedTiles;
        unsigned spawnCellNearSurfaceDistance;
        unsigned spawnCellNearCeilingDistance;
        float minimumDayLevel;
        float minimumLiquidLevel;
        float spawnCheckResolution;
        int spawnSurfaceCheckDistance;
        int spawnCeilingCheckDistance;
        float spawnProhibitedCheckPadding;
        float spawnCellLifetime;
        unsigned windowActivationBorder;
        bool debug;
    };
public:
    Spawner(ConstructionKey, Root& root, SpawnerSettings settings, bool active);
    ~Spawner();
    [[nodiscard]]
    static std::expected<std::shared_ptr<Spawner>, StarException> create(Root& root);

    void init(std::shared_ptr<SpawnerFacade> facade);
    // Despawns all spawned entities before shutting down
    [[nodiscard]]
    std::expected<void, StarException> uninit();

    // An inactive spawner will not spawn new entities into newly visited
    // regions.
    bool active() const;
    void set_active(bool active);

    // Activates the given spawn cells, spawning monsters in them if necessary.
    [[nodiscard]]
    std::expected<void, StarException> activate_region(RectF region);
    // Refreshes the lease and suppresses any unfinished spawning for these cells.
    [[nodiscard]]
    std::expected<void, StarException> activate_empty_region(RectF region);

    struct Window {
        RectF bounds;
        Vec2F velocity;
    };

    [[nodiscard]]
    std::expected<void, StarException> update(float dt, std::span<Window const> windows = {});
private:
    struct SpawnCellDebugInfo {
        SpawnParameters spawnParameters;
        int spawns;
        int spawnAttempts;
    };

    struct SpawnCellProgress;

    [[nodiscard]] std::expected<void, StarException> visit_region_(RectF const& region, bool empty);
    RectF cell_region_(Vec2I const& cellIndex) const;

    // Is the cell spawnable, and if so, what are the valid spawn parameters for it?
    [[nodiscard]]
    std::expected<std::optional<SpawnParameters>, StarException>
    spawn_parameters_for_cell_(Vec2I const& cellIndex) const;

    // Finds a position for the given bounding box inside the given spawn cell
    // which matches the given spawn parameters.
    [[nodiscard]]
    std::expected<std::optional<Vec2F>, StarException>
    adjust_spawn_region_(RectF const& spawnRegion, RectF const& boundBox,
                         SpawnParameters const& spawnParameters, List<Vec2F>& tryPositions,
                         std::size_t& tryPositionIndex) const;

    // Spawns monsters in a newly active cell
    [[nodiscard]]
    std::expected<void, StarException> spawn_in_cell_(Vec2I const& cell);
    [[nodiscard]] std::expected<void, StarException>
    resume_spawn_in_cell_(Vec2I const& cell, SpawnCellProgress& progress);

    [[nodiscard]]
    std::expected<void, StarException> debug_show_spawn_cells_(std::span<Window const> windows);

    Root& root_;
    SpawnerSettings settings_;
    bool active_;
    std::shared_ptr<SpawnerFacade> facade_;
    HashMap<EntityId, std::weak_ptr<Entity>> spawnedEntities_;
    HashMap<Vec2I, float> activeSpawnCells_;
    HashMap<Vec2I, std::unique_ptr<SpawnCellProgress>> pendingSpawnCells_;
    List<Vec2F> spawnCandidates_;
    HashMap<Vec2I, SpawnCellDebugInfo> debugSpawnInfo_;
};

}  // namespace Star

export module star.spawner;

export namespace Star {
using ::Star::SpawnerFacade;
using ::Star::Spawner;
using ::Star::Entity;
}  // namespace Star
