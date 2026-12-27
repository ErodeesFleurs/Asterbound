module;
import star.memory;
import star.xx_hash;
import star.json;
import star.id_map;
import star.set;
import star.btree;
import star.ordered_map;
import star.lru_cache;
import star.data_stream_devices;
import star.thread;
import star.btree_database;
import star.casting;
import star.data_stream;
import star.ordered_set;
import star.list;
import star.bi_map;
import star.game_types;
import star.vector;
import star.small_vector;
import star.string;
import star.map;
import star.io_device;
import star.format;
import star.version;
import star.rpc_promise;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import std;
import star.rect;
import star.worker_pool;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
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
import star.world_services;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;

import star.execution;
import star.world_pressure;
import star.task;

import star.byte_array;
namespace Star {
class Logger;

struct WorldStorageExceptionTag {
    static constexpr std::string_view name() {
        return "WorldStorageException";
    }
};
using WorldStorageException = StarError<WorldStorageExceptionTag, StarException>;

class EntityMap;
class WorldStorage;

using WorldChunks = HashMap<ByteArray, std::optional<ByteArray>>;

enum class SectorLoadLevel : std::uint8_t {
    None = 0,
    Tiles = 1,
    Entities = 2,

    Loaded = 2
};

enum class SectorGenerationLevel : std::uint8_t {
    None = 0,
    BaseTiles = 1,
    MicroDungeons = 2,
    CaveLiquid = 3,
    Finalize = 4,

    Complete = 4,

    Terraform = 5
};

struct WorldGeneratorFacade {
    using Sector = ServerTileSectorArray::Sector;

    WorldGeneratorFacade() = default;
    virtual ~WorldGeneratorFacade() = default;

    // Spatial prerequisites, each at the preceding level. The sector itself
    // advances in order and is never a dependency of its own.
    [[nodiscard]] virtual std::expected<List<Sector>, StarException>
    generation_dependencies(WorldStorage const& storage, Sector const& sector,
                            SectorGenerationLevel level) const = 0;

    // Speculation never owns a generation level. Only the storage turn may
    // consume a result, after load callbacks and before publishing BaseTiles.
    enum class BasePlan { Miss, Pending, Committed };
    static constexpr std::size_t PLAN_LIMIT = 12;
    virtual std::size_t plan_capacity() const = 0;
    virtual bool plan_sectors(WorldStorage const& storage, std::span<Sector const> wanted,
                              std::uint64_t publication) = 0;
    virtual BasePlan consume_plan(WorldStorage& storage, Sector sector, std::uint64_t publication,
                                  bool idle) = 0;
    virtual void cancel_plan(Sector sector) = 0;
    virtual void stop_planning() = 0;
    // Only a rejected, unpainted natural trial can yield. Resume from the
    // persisted BaseTiles level; a dropped hint restarts the search.
    [[nodiscard]] virtual std::expected<bool, StarException>
    advance_micro_dungeons(WorldStorage& storage, Sector sector,
                           std::chrono::steady_clock::time_point deadline) = 0;

    // A cold dependency wave. All cells are loaded and distinct. Publish no
    // tile writes on failure; storage publishes the levels after the join.
    [[nodiscard]] virtual std::expected<void, StarException>
    generate_base_wave(WorldStorage& storage, std::span<Sector const> sectors) = 0;

    // Should bring a given sector from generationLevel - 1 to generationLevel.
    [[nodiscard]] virtual std::expected<void, StarException>
    generate_sector_level(WorldStorage& storage, Sector const& sector,
                          SectorGenerationLevel generationLevel) = 0;

    [[nodiscard]] virtual std::expected<void, StarException>
    sector_load_level_changed(WorldStorage& storage, Sector const& sector,
                              SectorLoadLevel loadLevel) = 0;

    // Complete is the persisted terrain level. A save can also contain an
    // unconsumed population suffix; do not rerun Finalize to resume it.
    virtual bool population_pending(Sector const& sector) const = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    populate_sector(Sector const& sector) = 0;

    // Perform terraforming operations (biome reapplication) on the given sector
    [[nodiscard]] virtual std::expected<void, StarException>
    terraform_sector(WorldStorage& storage, Sector const& sector) = 0;

    // Called after an entity is loaded, but before the entity is added to the
    // EntityMap.
    [[nodiscard]] virtual std::expected<void, StarException>
    init_entity(WorldStorage& storage, EntityId newEntityId,
                std::shared_ptr<Entity> const& entity) = 0;

    // Called after the entity is removed from the entity map but before it is
    // stored.
    [[nodiscard]] virtual std::expected<void, StarException>
    destruct_entity(WorldStorage& storage, std::shared_ptr<Entity> const& entity) = 0;

    // Should return true if this entity should maintain the sector, false
    // otherwise.
    [[nodiscard]] virtual std::expected<bool, StarException>
    entity_keep_alive(WorldStorage& storage, std::shared_ptr<Entity> const& entity) const = 0;

    // Should return true if this entity should be stored along with the world,
    // false otherwise.
    [[nodiscard]] virtual std::expected<bool, StarException>
    entity_persistent(WorldStorage& storage, std::shared_ptr<Entity> const& entity) const = 0;

    // Queues up a microdungeon. Fulfills the rpc promise with the position the
    // microdungeon was placed at
    [[nodiscard]] virtual std::expected<RpcPromise<Vec2I>, StarException>
    enqueue_placement(List<BiomeItemDistribution> placements, std::optional<DungeonId> id) = 0;
};

// Handles paging entity and tile data in / out of disk backed storage for
// WorldServer and triggers initial generation.  Ties tile sectors to entity
// sectors. Loading an entity still requires a full border of resident tiles;
// the generator separately specifies which neighbors need completed stages.
//
// WorldStorage is designed so that once constructed, any exceptions triggered
// during loading, unloading, or generation that would result in an
// indeterminate world state cause the underlying database to be rolled back
// and then immediately closed.  The underlying database is committed by
// explicit close(), sync() or an admitted periodic save. Destruction never
// initiates a commit and must retire any outstanding database borrower.
class WorldStorage {
    WorldServices services_;
    WorldPressure::Reservation tileMemory_;
    struct SectorResources;
    struct PrefetchState;
    struct SaveState;
public:
    using Sector = ServerTileSectorArray::Sector;
    using TileArray = ServerTileSectorArray::Array;

    [[nodiscard]] static WorldChunks get_world_chunks_update(WorldChunks const& oldChunks,
                                                             WorldChunks const& newChunks);
    // Overlay only changed entries onto pending; return whether this comparison emitted any.
    static bool accumulate_world_chunks_update(WorldChunks& pending, WorldChunks const& oldChunks,
                                               WorldChunks const& newChunks);
    [[nodiscard]] static std::expected<void, StarException>
    apply_world_chunks_update_to_file(Logger& logger, String const& file,
                                      WorldChunks const& update);
    [[nodiscard]] static std::expected<WorldChunks, StarException>
    get_world_chunks_from_file(Logger& logger, String const& file);

    // Create a new world of the given size.
    [[nodiscard]] static std::expected<std::unique_ptr<WorldStorage>, StarException>
    create(WorldServices const& services, Vec2U const& worldSize, std::unique_ptr<IODevice> device,
           std::shared_ptr<WorldGeneratorFacade> const& generatorFacade);
    // Read an existing world.
    [[nodiscard]] static std::expected<std::unique_ptr<WorldStorage>, StarException>
    create(WorldServices const& services, std::unique_ptr<IODevice> device,
           std::shared_ptr<WorldGeneratorFacade> const& generatorFacade);
    // Read an in-memory world.
    [[nodiscard]] static std::expected<std::unique_ptr<WorldStorage>, StarException>
    create(WorldServices const& services, WorldChunks const& chunks,
           std::shared_ptr<WorldGeneratorFacade> const& generatorFacade);
    ~WorldStorage();
    // Unload and save all sectors, reporting persistence errors to the caller.
    [[nodiscard]] std::expected<void, StarException> close();

    [[nodiscard]] std::expected<VersionedJson, StarException> world_metadata();
    [[nodiscard]] std::expected<void, StarException>
    set_world_metadata(VersionedJson const& metadata);

    [[nodiscard]] std::expected<Json, StarException> mod_data(String const& key, Json const& def);
    [[nodiscard]] std::expected<void, StarException> set_mod_data(String const& key,
                                                                  Json const& value);

    std::shared_ptr<ServerTileSectorArray> const& tile_array() const;
    std::shared_ptr<EntityMap> const& entity_map() const;

    std::optional<Sector> sector_for_position(Vec2I const& position) const;
    [[nodiscard]] std::expected<List<Sector>, StarException>
    sectors_for_region(RectI const& region) const;
    std::optional<RectI> region_for_sector(Sector sector) const;

    SectorLoadLevel sector_load_level(Sector sector) const;
    // Returns the sector generation level if it is currently loaded, nothing
    // otherwise.
    std::optional<SectorGenerationLevel> sector_generation_level(Sector sector) const;
    // Returns true if the sector is both loaded and fully generated.
    bool sector_active(Sector) const;

    // Fully load the given sector and reset its TTL without triggering any
    // generation.
    [[nodiscard]] std::expected<void, StarException> load_sector(Sector sector);
    // Fully load, reset the TTL, and if necessary, fully generate the given
    // sector.
    [[nodiscard]] std::expected<void, StarException> activate_sector(Sector sector);
    // Explicit requests outlive camera changes. Monitoring refreshes the loaded
    // sector's TTL; speculative work alone must not keep a region resident.
    enum class Interest { Required, Arrival, Monitored, Forecast };
    static constexpr auto ARRIVAL_WINDOW = std::chrono::milliseconds(100);
    [[nodiscard]] std::expected<void, StarException>
    queue_sector_activation(Sector sector, Interest interest = Interest::Required);
    void finish_interest(std::chrono::steady_clock::time_point now);
    bool pending_arrival(std::chrono::steady_clock::time_point now) const;
    bool spare_capacity() const;

    // Immediately (synchronously) fully generates the sector, then flags it as requiring
    // terraforming (biome reapplication) which will be handled by the normal generation process
    [[nodiscard]] std::expected<void, StarException> trigger_terraform_sector(Sector sector);

    // Queues up a microdungeon. Fulfills the rpc promise with the position the
    // microdungeon was placed at
    [[nodiscard]] std::expected<RpcPromise<Vec2I>, StarException>
    enqueue_placement(List<BiomeItemDistribution> placements, std::optional<DungeonId> id);

    // Return the TTL if the sector has metadata and meets the requested load level.
    std::optional<float> sector_time_to_live(Sector sector,
                                             SectorLoadLevel minimum = SectorLoadLevel::None) const;
    // Set the given sector's time to live, if it is loaded at all.  Returns
    // false if the sector was not loaded so no action was taken.
    bool set_sector_time_to_live(Sector sector, float newTimeToLive);

    // Returns the position for a given unique entity if it exists in this world,
    // loaded or not.
    [[nodiscard]] std::expected<std::optional<Vec2F>, StarException>
    find_unique_entity(String const& uniqueId);

    // If the given unique entity is not loaded, loads its sector and then if the
    // unique entity is found, returns the entity id, otherwise null_entity_id.
    [[nodiscard]] std::expected<EntityId, StarException> load_unique_entity(String const& uniqueId);

    using GenerationPriorityPositions = SmallVector<Vec2F, 4>;

    struct GenerationView {
        Vec2F center;
        Vec2F halfSize;
        Vec2F player;
        Vec2F lead;

        GenerationView(RectF window, Vec2F position, Vec2F velocity);
        using Priority = std::tuple<unsigned, float, float>;
        Priority priority(WorldGeometry const& geometry, RectF const& sector) const;
    };

    void tune_prediction(std::span<GenerationView> views) const;
    void stop_planning();

    struct GenerationSlice {
        std::span<GenerationView const> views;
        std::chrono::steady_clock::time_point deadline;
        bool idle;
        bool async = false;
        bool visibleOnly = false;
    };

    // Limits the total number of generation level increases when a budget is given.
    // Live slices rank visible and approaching sectors across wrapped views.
    // Without views the explicit position collector retains stable distance order.
    [[nodiscard]] std::expected<void, StarException> generate_queue(
        std::optional<std::size_t> sectorGenerationLevelLimit,
        std::function<GenerationPriorityPositions()> const& collectPriorityPositions = {},
        std::function<GenerationPriorityPositions()> const& collectPredictions = {},
        bool deferPopulation = false, std::optional<GenerationSlice> slice = {});
    // Ticks down the TTL on sectors and generation queue entries, stores old
    // sectors, expires old generation queue entries, and unloads any zombie
    // entities.
    [[nodiscard]] std::expected<void, StarException>
    tick(float dt, std::optional<std::reference_wrapper<String const>> worldId = std::nullopt);

    // Force ignores master keep-alive, but replicas pin their sector until detached.
    [[nodiscard]] std::expected<void, StarException> unload_all(bool force = false);

    // Owner-only. Requests arriving during a save collapse to one fresh capture.
    [[nodiscard]] std::expected<void, StarException>
    request_save(std::optional<VersionedJson> metadata = {});
    [[nodiscard]] std::expected<bool, StarException> poll_save();

    // Sync all active sectors without unloading them, and commits the underlying
    // database.
    [[nodiscard]] std::expected<void, StarException> sync();

    // Syncs all active sectors to disk and stores the full content of the world
    // into memory.
    [[nodiscard]] std::expected<WorldChunks, StarException> read_chunks();

    // Deterministic replay checkpoints for sector metadata and generation order.
    [[nodiscard]] std::expected<ByteArray, StarException> capture_replay_state() const;
    [[nodiscard]] std::expected<void, StarException> restore_replay_state(ByteArray const& state);
    [[nodiscard]] std::expected<void, StarException>
    restore_replay_sectors(List<Sector> const& sectors, ByteArray const& state);

    // if this is set, all terrain generation is assumed to be handled by dungeon placement
    // and steps such as microdungeons, biome objects and grass mods will be skipped
    bool floating_dungeon_world() const;
    void set_floating_dungeon_world(bool floatingDungeonWorld);
private:
    enum class StoreType : std::uint8_t {
        Metadata = 0,
        TileSector = 1,
        EntitySector = 2,
        UniqueIndex = 3,
        SectorUniques = 4,
        ModData = 5
    };

    [[nodiscard]] std::expected<std::pair<ByteArray, JsonObject>, StarException>
    mod_bucket_(String const& name);

    using SectorAndPosition = std::pair<Sector, Vec2F>;

    struct WorldMetadataStore {
        Vec2U worldSize;
        VersionedJson userMetadata;
    };

    using EntitySectorStore = List<VersionedJson>;
    // Map of uuid to entity's position and sector they were stored in.
    using UniqueIndexStore = HashMap<String, SectorAndPosition>;
    // Set of unique ids that are stored in a given sector
    using SectorUniqueStore = HashSet<String>;

    struct TileSectorStore {
        TileSectorStore();

        // Also store generation level along with tiles, simply because tiles are
        // the first things to be loaded and the last to be stored.
        SectorGenerationLevel generationLevel;

        VersionNumber tileSerializationVersion;
        std::unique_ptr<TileArray> tiles;
    };

    struct SectorMetadata {
        SectorMetadata();

        SectorLoadLevel loadLevel;
        SectorGenerationLevel generationLevel;
        float timeToLive;
    };

    struct GenerationQueueEntry {
        float timeToLive;
        float sortKey = 0.0f;  // Recomputed in place before each sort.
        Interest interest = Interest::Required;
        bool refreshed = false;
        std::chrono::steady_clock::time_point arrivalUntil{};
        GenerationView::Priority priority{};
        std::size_t viewer = 0;
    };

    [[nodiscard]] static std::expected<ByteArray, StarException> metadata_key_();
    [[nodiscard]] static std::expected<WorldMetadataStore, StarException>
    read_world_metadata_(ByteArray const& data);
    [[nodiscard]] static std::expected<ByteArray, StarException>
    write_world_metadata_(WorldMetadataStore const& metadata);
    [[nodiscard]] static std::expected<ByteArray, StarException>
    serialize_metadata_(WorldMetadataStore const& metadata);

    [[nodiscard]] static std::expected<ByteArray, StarException>
    entity_sector_key_(Sector const& sector);
    [[nodiscard]] static std::expected<EntitySectorStore, StarException>
    read_entity_sector_(ByteArray const& data);
    [[nodiscard]] static std::expected<ByteArray, StarException>
    write_entity_sector_(EntitySectorStore const& store);
    [[nodiscard]] static std::expected<ByteArray, StarException>
    serialize_entities_(EntitySectorStore const& store);

    [[nodiscard]] static std::expected<ByteArray, StarException>
    tile_sector_key_(Sector const& sector);
    [[nodiscard]] static std::expected<TileSectorStore, StarException>
    read_tile_sector_(SectorResources& resources, ByteArray const& data);
    [[nodiscard]] std::expected<void, StarException>
    store_tile_sector_(Sector const& sector, SectorGenerationLevel generationLevel,
                       std::unique_ptr<TileArray> tiles);

    [[nodiscard]] static std::expected<ByteArray, StarException>
    unique_index_key_(String const& uniqueId);
    [[nodiscard]] static std::expected<UniqueIndexStore, StarException>
    read_unique_index_store_(ByteArray const& data);
    [[nodiscard]] static std::expected<ByteArray, StarException>
    write_unique_index_store_(UniqueIndexStore const& store);

    [[nodiscard]] static std::expected<ByteArray, StarException>
    sector_unique_key_(Sector const& sector);
    [[nodiscard]] static std::expected<SectorUniqueStore, StarException>
    read_sector_unique_store_(ByteArray const& data);
    [[nodiscard]] static std::expected<ByteArray, StarException>
    write_sector_unique_store_(SectorUniqueStore const& store);

    [[nodiscard]] static std::expected<void, StarException>
    open_database_(BTreeDatabase& db, std::unique_ptr<IODevice> device);

    explicit WorldStorage(WorldServices const& services);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    StarException invalidate_(StarException error, std::string context);

    bool belongs_in_sector_(Sector const& sector, Vec2F const& position) const;

    // Generate a random TTL value in the configured range
    [[nodiscard]] std::expected<float, StarException> randomized_sector_ttl_() const;

    // Generate the given sector to the given generation level.  If
    // sectorGenerationLevelLimit is given, stops work as soon as the given
    // number of generation level changes has occurred.  Returns whether the
    // given sector was fully generated, and the total number of generation
    // levels increased.  If any sector's generation level is brought up at all,
    // it will also reset the TTL for that sector.
    [[nodiscard]] std::expected<std::pair<bool, std::size_t>, StarException>
    generate_sector_to_level_(SectorResources& resources, Sector const& sector,
                              SectorGenerationLevel targetGenerationLevel,
                              std::size_t sectorGenerationLevelLimit = npos,
                              std::chrono::steady_clock::time_point deadline =
                                  std::chrono::steady_clock::time_point::max());

    // Bring the sector up to the given load level, and all surrounding sectors
    // as appropriate.  If the load level is brought up, also resets the TTL.
    [[nodiscard]] std::expected<void, StarException>
    load_sector_to_level_(SectorResources& resources, Sector const& sector,
                          SectorLoadLevel targetLoadLevel);

    // Queue an asynchronous tile-sector pre-read, coalescing existing work.
    [[nodiscard]] std::expected<void, StarException> prefetch_sector_(Sector sector);
    // Invalidate any pending or completed prefetch for this sector.
    void cancel_prefetch_(Sector sector);
    // Stop all prefetch work and wait for every tracked task to retire.
    [[nodiscard]] std::expected<void, StarException> drain_prefetches_();
    // Consume only a completed tile sector matching the content publication.
    [[nodiscard]] std::optional<TileSectorStore>
    take_prefetched_tile_sector_(Sector sector, std::uint64_t publication);

    // Store and unload the given sector to the given level, given the state of
    // the surrounding sectors.  If force is true, will always unload to the
    // given level.
    [[nodiscard]] std::expected<bool, StarException>
    unload_sector_to_level_(SectorResources& resources, Sector const& sector,
                            SectorLoadLevel targetLoadLevel, bool force = false);

    // Sync this sector to disk without unloading it.
    [[nodiscard]] std::expected<void, StarException> sync_sector_(SectorResources& resources,
                                                                  Sector const& sector);
    [[nodiscard]] std::expected<void, StarException>
    sync_sectors_(bool background, std::optional<VersionedJson> metadata);
    [[nodiscard]] std::expected<void, StarException> await_save_();
    [[nodiscard]] std::expected<void, StarException>
    write_changed_(StoreType type, ByteArray const& key, ByteArray const& data);
    // Wait for background tile serialization and apply queued tile writes in
    // submission order. A failure discards the batch without inserting it.
    [[nodiscard]] std::expected<void, StarException> flush_pending_saves_();
    // Cancel background tile serialization and drop queued writes without
    // touching the database. Used by destruction and failed storage teardown.
    void discard_pending_saves_();

    // Returns the sectors within world_sector_size of the given sector.  This is
    // *not exactly the same* as the surrounding 9 sectors in a square pattern,
    // because first this does not return invalid sectors, and second, If a world
    // is not evenly divided by the sector size, this may return extra sectors on
    // one side because they are within range.
    [[nodiscard]] std::expected<List<Sector>, StarException>
    adjacent_sectors_(Sector const& sector) const;

    // Replace the sector uniques for this sector with the given set
    [[nodiscard]] std::expected<void, StarException>
    update_sector_uniques_(Sector const& sector, UniqueIndexStore const& sectorUniques);
    // Merge the stored sector uniques for this sector with the given set
    [[nodiscard]] std::expected<void, StarException>
    merge_sector_uniques_(Sector const& sector, UniqueIndexStore const& sectorUniques);

    [[nodiscard]] std::expected<std::optional<SectorAndPosition>, StarException>
    get_unique_index_entry_(String const& uniqueId);
    [[nodiscard]] std::expected<void, StarException>
    set_unique_index_entry_(String const& uniqueId, SectorAndPosition const& sectorAndPosition);
    // Remove the index entry for this unique id, if the index entry found points
    // to the given sector
    [[nodiscard]] std::expected<void, StarException>
    remove_unique_index_entry_(String const& uniqueId, Sector const& sector);

    void plan_generation_(SectorResources& resources, GenerationSlice const& slice);

    Vec2F sectorTimeToLive_;
    float generationQueueTimeToLive_;

    std::shared_ptr<ServerTileSectorArray> tileArray_;
    std::shared_ptr<EntityMap> entityMap_;
    std::shared_ptr<WorldGeneratorFacade> generatorFacade_;

    bool floatingDungeonWorld_;

    struct PendingTileSave {
        Sector sector;
        ByteArray key;
        TaskFuture<ByteArray> encoded;
    };

    std::optional<ExecutionScope> saveScope_;
    std::deque<PendingTileSave> pendingTileSaves_;

    StableHashMap<Sector, SectorMetadata> sectorMetadata_;
    List<std::pair<Sector, SectorMetadata>> tickCandidates_;
    OrderedHashMap<Sector, GenerationQueueEntry> generationQueue_;
    BTreeDatabase db_;
    std::unique_ptr<PrefetchState> prefetch_;
    std::unique_ptr<SaveState> saves_;
};

}  // namespace Star

export module star.world_storage;

export namespace Star {
using ::Star::WorldStorageExceptionTag;
using ::Star::WorldStorageException;
using ::Star::EntityMap;
using ::Star::WorldGeneratorFacade;
using ::Star::WorldStorage;
using ::Star::WorldChunks;
using ::Star::SectorLoadLevel;
using ::Star::SectorGenerationLevel;
}  // namespace Star
