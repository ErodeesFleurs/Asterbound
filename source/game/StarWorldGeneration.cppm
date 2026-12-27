module;
import star.format;
import star.json;
import star.xx_hash;
import star.vector;
import star.set;
import star.map;
import star.random;
import star.game_types;
import star.material_types;
import star.poly;
import star.list;
import star.bi_map;
import std;
import star.rect;
import star.thread;
import star.worker_pool;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.string;
import star.image;
import star.ordered_map;
import star.lru_cache;
import star.id_map;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.casting;
import star.ordered_set;
import star.rpc_promise;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;

import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;

import star.item_descriptor;
import star.world_geometry;
import star.dungeon_generator;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.cellular_liquid;
import star.plant_database;
import star.biome_placement;

import star.falling_blocks_agent;

namespace Star {
class WorldServer;
class Plant;
class ContentSnapshot;
class MaterialDatabase;
}  // namespace Star

import star.micro_dungeon;
import star.world_template;
import star.spawn_type_database;
import star.spawner;

namespace Star {

class LiquidWorld : public CellularLiquidWorld<LiquidId> {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<LiquidWorld>, StarException>
    create(WorldServer& world);

    Vec2I unique_location(Vec2I const& location) const override;
    [[nodiscard]] std::expected<CellularLiquidCell<LiquidId>, StarException>
    cell(Vec2I const& location) const override;
    [[nodiscard]] std::expected<float, StarException>
    drain_level(Vec2I const& location) const override;
    [[nodiscard]] std::expected<void, StarException>
    set_flow(Vec2I const& location, CellularLiquidFlowCell<LiquidId> const& flow) override;
    [[nodiscard]] std::expected<void, StarException>
    liquid_interaction(Vec2I const& a, LiquidId aLiquid, Vec2I const& b, LiquidId bLiquid) override;
    [[nodiscard]] std::expected<void, StarException>
    liquid_collision(Vec2I const& pos, LiquidId liquid, Vec2I const& blockPos) override;
private:
    explicit LiquidWorld(WorldServer& world) : worldServer_(world) {}
    WorldServer& worldServer_;
};

class FallingBlocksWorld : public FallingBlocksFacade {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<FallingBlocksWorld>, StarException>
    create(WorldServer& world);

    [[nodiscard]] std::expected<FallingBehavior, StarException>
    source_behavior(Vec2I const& pos) override;
    [[nodiscard]] std::expected<bool, StarException> target_open(Vec2I const& pos) override;
    [[nodiscard]] std::expected<BlockMoveResult, BlockMoveError>
    move_block(Vec2I const& from, Vec2I const& to) override;
private:
    explicit FallingBlocksWorld(WorldServer& world) : worldServer_(world) {}
    WorldServer& worldServer_;
};

class DungeonGeneratorWorld : public DungeonGeneratorWorldFacade {
public:
    // Only initial terrestrial placement may leave actors for sector finalization.
    enum class Actors { Immediate, OnActivation };
    using PrepareTerrain = dungeon::PrepareFootprint;
    DungeonGeneratorWorld(WorldServer& worldServer, bool markForActivation,
                          Actors actors = Actors::Immediate, PrepareTerrain const& prepare = {});

    // Initial world creation only. Live placement and recording facades keep
    // their individual setter callbacks.
    void enable_tile_batches() {
        tileBatches_ = true;
    }
    [[nodiscard]] std::expected<void, StarException> write_materials(WorldGeometry const& geometry,
                                                                     TileLayers const& layers,
                                                                     TileLayer layer) override;
    [[nodiscard]] std::expected<void, StarException> write_mods(WorldGeometry const& geometry,
                                                                TileLayers const& layers) override;
    [[nodiscard]] std::expected<void, StarException>
    write_dungeon_ids(Map<Vec2I, DungeonId> const& ids) override;

    [[nodiscard]] std::expected<void, StarException> mark_region(RectI const& region) override;
    [[nodiscard]] std::expected<void, StarException> mark_terrain(PolyF const& region) override;
    [[nodiscard]] std::expected<void, StarException> mark_space(PolyF const& region) override;

    [[nodiscard]] std::expected<void, StarException>
    set_foreground_material(Vec2I const& position, MaterialId material, MaterialHue hueShift,
                            MaterialColorVariant colorVariant) override;
    [[nodiscard]] std::expected<void, StarException>
    set_background_material(Vec2I const& position, MaterialId material, MaterialHue hueShift,
                            MaterialColorVariant colorVariant) override;
    [[nodiscard]] std::expected<void, StarException>
    set_foreground_mod(Vec2I const& position, ModId mod, MaterialHue hueShift) override;
    [[nodiscard]] std::expected<void, StarException>
    set_background_mod(Vec2I const& position, ModId mod, MaterialHue hueShift) override;
    [[nodiscard]] std::expected<void, StarException> place_object(Vec2I const& pos,
                                                                  String const& objectName,
                                                                  Star::Direction direction,
                                                                  Json const& parameters) override;
    [[nodiscard]] std::expected<void, StarException>
    place_vehicle(Vec2F const& pos, String const& vehicleName, Json const& parameters) override;
    [[nodiscard]] std::expected<void, StarException>
    place_surface_biome_items(Vec2I const& pos) override;
    [[nodiscard]] std::expected<void, StarException> place_biome_tree(Vec2I const& pos) override;
    [[nodiscard]] std::expected<void, StarException> add_drop(Vec2F const& position,
                                                              ItemDescriptor const& item) override;
    [[nodiscard]] std::expected<void, StarException> spawn_npc(Vec2F const& position,
                                                               Json const& parameters) override;
    [[nodiscard]] std::expected<void, StarException>
    spawn_stagehand(Vec2F const& position, Json const& definition) override;
    [[nodiscard]] std::expected<void, StarException> set_liquid(Vec2I const& pos,
                                                                LiquidStore const& liquid) override;
    [[nodiscard]] std::expected<void, StarException>
    set_player_start(Vec2F const& startPosition) override;
    [[nodiscard]] std::expected<void, StarException>
    connect_wire_group(List<Vec2I> const& wireGroup) override;
    [[nodiscard]] std::expected<void, StarException> set_tile_protection(DungeonId dungeonId,
                                                                         bool isProtected) override;
    [[nodiscard]] std::expected<bool, StarException> check_solid(Vec2I const& position,
                                                                 TileLayer layer) override;
    [[nodiscard]] std::expected<bool, StarException> check_open(Vec2I const& position,
                                                                TileLayer open) override;
    [[nodiscard]] std::expected<bool, StarException>
    check_ocean_liquid(Vec2I const& position) override;
    [[nodiscard]] std::expected<DungeonId, StarException>
    get_dungeon_id_at(Vec2I const& position) override;
    [[nodiscard]] std::expected<void, StarException>
    set_dungeon_id_at(Vec2I const& position, DungeonId dungeonId) override;
    [[nodiscard]] std::expected<void, StarException>
    clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions,
                        bool clearAnchoredObjects) override;

    WorldGeometry get_world_geometry() const override;
private:
    void notify_tile_(Vec2I const& position);
    [[nodiscard]] std::expected<void, StarException>
    place_plant_(ContentSnapshot const& content, std::shared_ptr<Plant> const& plant,
                 Vec2I const& position);
    [[nodiscard]] std::expected<void, StarException>
    place_biome_items_(ContentSnapshot const& content, Vec2I const& pos,
                       List<BiomeItemPlacement>& potentialItems);

    WorldServer& worldServer_;
    bool markForActivation_;
    bool tileBatches_ = false;
    Actors actors_;
    PrepareTerrain prepare_;
};

class SpawnerWorld : public SpawnerFacade {
public:
    explicit SpawnerWorld(WorldServer& worldServer);

    WorldGeometry geometry() const override;
    List<RectF> client_windows() const override;
    [[nodiscard]] std::expected<bool, StarException>
    signal_region(RectF const& region) const override;
    [[nodiscard]] std::expected<CollisionKind, StarException>
    collision(Vec2I const& position) const override;
    [[nodiscard]] std::expected<bool, StarException>
    is_free_space(RectF const& area) const override;
    [[nodiscard]] std::expected<bool, StarException>
    is_background_empty(Vec2I const& position) const override;
    LiquidLevel liquid_level(Vec2I const& position) const override;
    [[nodiscard]] std::expected<bool, StarException>
    spawning_prohibited(RectF const& area) const override;
    std::uint64_t spawn_seed() const override;
    [[nodiscard]] std::expected<std::shared_ptr<SpawnProfile const>, StarException>
    spawn_profile(Vec2F const& position) const override;
    float day_level() const override;
    [[nodiscard]] std::expected<float, StarException> threat_level() const override;
    [[nodiscard]] std::expected<EntityId, StarException>
    spawn_entity(std::shared_ptr<Entity> entity) const override;
    [[nodiscard]] std::expected<void, StarException> despawn_entity(EntityId entityId) override;
    std::shared_ptr<Entity> get_entity(EntityId entityId) const override;
private:
    WorldServer& worldServer_;
};

class WorldGenerator : public WorldGeneratorFacade {
public:
    WorldGenerator(WorldServer& server);
    ~WorldGenerator() override;

    std::size_t plan_capacity() const override;
    bool plan_sectors(WorldStorage const& storage, std::span<Sector const> wanted,
                      std::uint64_t publication) override;
    BasePlan consume_plan(WorldStorage& storage, Sector sector, std::uint64_t publication,
                          bool idle) override;
    void cancel_plan(Sector sector) override;
    void stop_planning() override;
    [[nodiscard]] std::expected<bool, StarException>
    advance_micro_dungeons(WorldStorage& storage, Sector sector,
                           std::chrono::steady_clock::time_point deadline) override;

    [[nodiscard]] std::expected<List<Sector>, StarException>
    generation_dependencies(WorldStorage const& storage, Sector const& sector,
                            SectorGenerationLevel level) const override;

    [[nodiscard]] std::expected<void, StarException>
    generate_base_wave(WorldStorage& storage, std::span<Sector const> sectors) override;
    [[nodiscard]] std::expected<void, StarException>
    generate_sector_level(WorldStorage& worldStorage, Sector const& sector,
                          SectorGenerationLevel generationLevel) override;
    [[nodiscard]] std::expected<void, StarException>
    sector_load_level_changed(WorldStorage& worldStorage, Sector const& sector,
                              SectorLoadLevel loadLevel) override;
    [[nodiscard]] std::expected<void, StarException>
    terraform_sector(WorldStorage& worldStorage, Sector const& sector) override;
    bool population_pending(Sector const& sector) const override;
    [[nodiscard]] std::expected<void, StarException> populate_sector(Sector const& sector) override;
    [[nodiscard]] std::expected<void, StarException>
    init_entity(WorldStorage& worldStorage, EntityId entityId,
                std::shared_ptr<Entity> const& entity) override;
    [[nodiscard]] std::expected<void, StarException>
    destruct_entity(WorldStorage& worldStorage, std::shared_ptr<Entity> const& entity) override;
    [[nodiscard]] std::expected<bool, StarException>
    entity_keep_alive(WorldStorage& worldStorage,
                      std::shared_ptr<Entity> const& entity) const override;
    [[nodiscard]] std::expected<bool, StarException>
    entity_persistent(WorldStorage& worldStorage,
                      std::shared_ptr<Entity> const& entity) const override;
    [[nodiscard]] std::expected<RpcPromise<Vec2I>, StarException>
    enqueue_placement(List<BiomeItemDistribution> distributions,
                      std::optional<DungeonId> id) override;

    [[nodiscard]] std::expected<void, StarException> replace_biome_blocks(ServerTile& tile);
private:
    enum class QueuedPlacementState { Pending, Placing, Fulfilled };

    struct QueuedPlacement {
        List<BiomeItemDistribution> const distributions;
        std::optional<DungeonId> dungeonId;
        RpcPromiseKeeper<Vec2I> promise;
        QueuedPlacementState state = QueuedPlacementState::Pending;
    };

    struct MicroDungeonProgress {
        List<std::shared_ptr<QueuedPlacement>> queue;
        List<WorldTemplate::MicroDungeonItem> trials;
        List<MicroDungeonFactory::Layout> layouts;
        std::size_t nextTrial = 0;
        std::optional<Set<Vec2I>> modifiedTiles;
        std::size_t nextTile = 0;
        bool painted = false;
        bool paused = false;
    };

    struct ActiveMicroDungeonSector {
        Sector sector;
        std::optional<std::reference_wrapper<ActiveMicroDungeonSector const>> previous;
    };

    struct Candidates {
        std::uint64_t revision;
        std::optional<List<WorldTemplate::MicroDungeonItem>> trials;
        List<BiomeItemPlacement> decorations;
        List<MicroDungeonFactory::Layout> layouts{};
        std::uint64_t publication{};
        std::weak_ptr<WorldTemplate const> source{};
        std::size_t nextTrial = 0;
    };
    // Pure hints only. Missing, stale or evicted entries use the ordinary stage.
    HashLruCache<Sector, Candidates> candidates_{32};
    struct BaseScratch;
    std::unique_ptr<BaseScratch> baseScratch_;
    struct Planning;
    std::unique_ptr<Planning> planning_;

    [[nodiscard]] std::expected<void, StarException>
    prepare_tiles_(ContentSnapshot const& content, WorldStorage& worldStorage,
                   std::span<Sector const> sectors);
    void bypass_plan_(Sector sector);
    void reuse_late_plan_(Sector sector);
    [[nodiscard]] std::expected<void, StarException>
    collect_micro_dungeon_trials_(WorldTemplate const& worldTemplate, RectI const& sectorTiles,
                                  MicroDungeonProgress& progress) const;
    [[nodiscard]] std::expected<void, StarException>
    run_micro_dungeon_trials_(WorldStorage& storage, WorldTemplate const& worldTemplate,
                              RectI const& sectorTiles, MicroDungeonProgress& progress,
                              std::chrono::steady_clock::time_point deadline);
    [[nodiscard]] std::expected<void, StarException>
    generate_cave_liquid_(ContentSnapshot const& content, WorldStorage& worldStorage,
                          Sector const& sector);
    [[nodiscard]] std::expected<void, StarException> prepare_sector_(ContentSnapshot const& content,
                                                                     WorldStorage& worldStorage,
                                                                     Sector const& sector);
    [[nodiscard]] std::expected<void, StarException>
    prepare_sector_biome_blocks_(ContentSnapshot const& content, WorldStorage& worldStorage,
                                 Sector const& sector);

    [[nodiscard]] std::expected<void, StarException> reapply_biome_(ContentSnapshot const& content,
                                                                    WorldStorage& worldStorage,
                                                                    Sector const& sector);

    // Neighbor planning and the flood share only template data. Never cache
    // live openings or a neighbor's generation level across world operations.
    struct CaveSource {
        RectI bounds;
        std::weak_ptr<WorldTemplate const> world;
        std::uint64_t revision;
        std::int64_t x{}, y{}, step{};
        LiquidId liquid{};
        bool fillMicrodungeons{}, enclose{};
    };
    mutable std::array<std::optional<CaveSource>, 16> caveSources_;
    [[nodiscard]] std::expected<std::reference_wrapper<CaveSource const>, StarException>
    cave_source_(std::shared_ptr<WorldTemplate const> const& world, Sector sector,
                 RectI const& bounds) const;
    struct CaveFlood;
    std::unique_ptr<CaveFlood> caveFlood_;

    // Special plant placement routine that does slight terrain adjustments to
    // fit plants.
    [[nodiscard]] std::expected<bool, StarException>
    place_plant_(MaterialDatabase const& materials, WorldStorage& worldStorage,
                 std::shared_ptr<Plant> const& plant, Vec2I const& position);

    WorldServer& worldServer_;
    MicroDungeonFactory microDungeonFactory_;
    List<std::shared_ptr<QueuedPlacement>> queuedPlacements_;
    std::optional<std::reference_wrapper<ActiveMicroDungeonSector const>> activeMicroDungeonSector_;
    std::map<Sector, MicroDungeonProgress> microDungeonRetries_;
};

}  // namespace Star

export module star.world_generation;

export namespace Star {
using ::Star::LiquidWorld;
using ::Star::FallingBlocksWorld;
using ::Star::DungeonGeneratorWorld;
using ::Star::SpawnerWorld;
using ::Star::WorldGenerator;
}  // namespace Star
