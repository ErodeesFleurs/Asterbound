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
    virtual List<RectF> client_windows() const = 0;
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
    virtual std::shared_ptr<Entity> get_entity(EntityId entity_id) const = 0;
    [[nodiscard]]
    virtual std::expected<void, StarException> despawn_entity(EntityId entity_id) = 0;
};

class Root;
class Spawner {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    struct SpawnerSettings {
        unsigned spawn_cell_size;
        unsigned spawn_cell_minimum_empty_tiles;
        unsigned spawn_cell_minimum_liquid_tiles;
        unsigned spawn_cell_minimum_near_surface_tiles;
        unsigned spawn_cell_minimum_near_ceiling_tiles;
        unsigned spawn_cell_minimum_air_tiles;
        unsigned spawn_cell_minimum_exposed_tiles;
        unsigned spawn_cell_near_surface_distance;
        unsigned spawn_cell_near_ceiling_distance;
        float minimum_day_level;
        float minimum_liquid_level;
        float spawn_check_resolution;
        int spawn_surface_check_distance;
        int spawn_ceiling_check_distance;
        float spawn_prohibited_check_padding;
        float spawn_cell_lifetime;
        unsigned window_activation_border;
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

    [[nodiscard]]
    std::expected<void, StarException> update(float dt);
private:
    struct SpawnCellDebugInfo {
        SpawnParameters spawn_parameters;
        int spawns;
        int spawn_attempts;
    };

    struct SpawnCellProgress;

    [[nodiscard]] std::expected<void, StarException> visit_region(RectF const& region, bool empty);
    RectF cell_region(Vec2I const& cell_index) const;

    // Is the cell spawnable, and if so, what are the valid spawn parameters for it?
    [[nodiscard]]
    std::expected<std::optional<SpawnParameters>, StarException>
    spawn_parameters_for_cell(Vec2I const& cell_index) const;

    // Finds a position for the given bounding box inside the given spawn cell
    // which matches the given spawn parameters.
    [[nodiscard]]
    std::expected<std::optional<Vec2F>, StarException>
    adjust_spawn_region(RectF const& spawn_region, RectF const& bound_box,
                        SpawnParameters const& spawn_parameters, List<Vec2F>& try_positions,
                        std::size_t& try_position_index) const;

    // Spawns monsters in a newly active cell
    [[nodiscard]]
    std::expected<void, StarException> spawn_in_cell(Vec2I const& cell);
    [[nodiscard]] std::expected<void, StarException>
    resume_spawn_in_cell(Vec2I const& cell, SpawnCellProgress& progress);

    [[nodiscard]]
    std::expected<void, StarException> debug_show_spawn_cells(List<RectF> const& windows);

    Root& m_root;
    SpawnerSettings m_settings;
    bool m_active;
    std::shared_ptr<SpawnerFacade> m_facade;
    HashMap<EntityId, std::weak_ptr<Entity>> m_spawned_entities;
    HashMap<Vec2I, float> m_active_spawn_cells;
    HashMap<Vec2I, std::unique_ptr<SpawnCellProgress>> m_pending_spawn_cells;
    List<Vec2F> m_spawn_candidates;
    HashMap<Vec2I, SpawnCellDebugInfo> m_debug_spawn_info;
};

}  // namespace Star

export module star.spawner;

export namespace Star {
using ::Star::SpawnerFacade;
using ::Star::Spawner;
using ::Star::Entity;
}  // namespace Star
