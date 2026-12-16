module;
import star.json;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.string;

import star.asset_source;
import star.assets;
import star.asset_graph;
import star.content_runtime;
import star.root_base;
import star.engine_kernel;
import star.execution;
import star.resource_loader;
import star.resource_budget;
import star.task;
import star.configuration;
import star.random;
import star.game_types;
import star.curve25519;
import star.songbook;
import star.worker_pool;

namespace Star {

class ItemDatabase;
class MaterialDatabase;
class ObjectDatabase;
class PlantDatabase;
class ProjectileDatabase;
class MonsterDatabase;
class NpcDatabase;
class StagehandDatabase;
class VehicleDatabase;
class PlayerFactory;
class EntityFactory;
class TerrainDatabase;
class BiomeDatabase;
class LiquidsDatabase;
class StatusEffectDatabase;
class DamageDatabase;
class ParticleDatabase;
class EffectSourceDatabase;
class FunctionDatabase;
class TreasureDatabase;
class DungeonDefinitions;
class TilesetDatabase;
class StatisticsDatabase;
class EmoteProcessor;
class SpeciesDatabase;
class ImageMetadataDatabase;
class VersioningDatabase;
class QuestTemplateDatabase;
class AiDatabase;
class TechDatabase;
class CodexDatabase;
class BehaviorDatabase;
class TenantDatabase;
class PatternedNameGenerator;
class DanceDatabase;
class SpawnTypeDatabase;
class RadioMessageDatabase;
class CollectionDatabase;
class ModStorage;

// Owns persistent services and the replaceable content runtime.
// Root and its resources are thread safe. Initialization must finish before
// dependent work starts; all borrowers and dependent threads must finish before
// the owning Root is destroyed.
class Root final : public RootBase {
public:
    struct Settings {
        Assets::Settings assetsSettings;

        // Asset sources are scanned for in the given directories, in order.
        StringList assetDirectories;

        // Just raw asset source paths.
        StringList assetSources;

        Json defaultConfiguration;

        // Top-level storage directory under which all game data is saved
        String storageDirectory;

        // Directory to store logs - if not set, uses storage directory and keeps old logs in seperate folder
        std::optional<String> logDirectory;

        // Name of the log file that should be written, if any, relative to the
        // log directory
        std::optional<String> logFile;

        // Number of rotated log file backups
        unsigned logFileBackups;

        // Maximum active log bytes before rotation; zero disables runtime rotation.
        std::uint64_t logFileSizeLimit = 32 * 1024 * 1024;

        // The minimum log level to write to any log sink
        LogLevel logLevel;

        // If true, doesn't write any logging to stdout, only to the log file if
        // given.
        bool quiet;

        // If true, loads UGC from platform services if available. True by default.
        bool includeUGC;

        // If given, will write changed configuration to the given file within the
        // storage directory.
        std::optional<String> runtimeConfigFile;

        // Disable only for isolated consumers that explicitly seed the simulation RNG.
        bool mixRandomEntropy = true;
    };

    // Initializes the starbound root object and does the initial load.  All of
    // the Root members will be just in time loaded as they are accessed, unless
    // fully_load is called beforehand.
    [[nodiscard]] static std::expected<std::unique_ptr<Root>, StarException>
    create(Settings settings);

    Root(Root const&) = delete;
    Root& operator=(Root const&) = delete;

    ~Root() override;

    // Validate and atomically replace the loaded catalogs and configuration.
    [[nodiscard]] std::expected<void, StarException> reload();
    // Supply every edited virtual path. Discovery also detects additions, removals,
    // provider overrides and patch order changes without a path hint.
    [[nodiscard]] std::expected<void, StarException> reload_changed(StringList const& paths);
    // No argument: full replacement. A path list selects incremental reload.
    // Async requests coalesce until commit. Notifications run on the coordinator.
    [[nodiscard]] Task<ReloadResult> reload_async(std::optional<StringList> paths = {});

    // Stage mod directories for the next asset build. With reload enabled, replace
    // the directories and invalidate all catalog slots at the same publication point.
    [[nodiscard]] std::expected<void, StarException> load_mods(StringList directories,
                                                               bool reloadNow = true);

    // Owns the parallel load, not the Root. Retire it before destroying the Root.
    // Dropping an unfinished load stops pending branches and drains borrowers.
    class Loading {
    public:
        explicit Loading(Root& root);
        bool done() const;
        void request_stop() const;
        // Published by done(), including on cancellation or failure.
        std::optional<std::reference_wrapper<ResourceLoadReport const>> report() const&;
        void report() const&& = delete;
        [[nodiscard]] std::expected<void, StarException> finish();
    private:
        Task<void> run_(Root& root);
        ExecutionRuntime runtime_;
        ResourceLoadReport report_;
        // On early destruction the scope stops and drains its borrowers before
        // the report and the dedicated worker domain are released.
        std::optional<ExecutionScope> scope_;
        TaskFuture<void> result_;
    };

    // Ensures all Root members are loaded without waiting for them to be auto
    // loaded.
    [[nodiscard]] std::expected<void, StarException> fully_load();

    // Successful publications only. Synchronous calls notify on the caller;
    // async observers must marshal thread-affine work back to the consumer.
    [[nodiscard]] ListenerSubscription subscribe_reload(std::weak_ptr<Listener> reloadListener);
    [[nodiscard]] ListenerSubscription subscribe_validation(std::weak_ptr<Listener> validator);

    [[nodiscard]] std::expected<void, StarException> hot_reload();
    ResourceBudget const& resource_budget() const noexcept {
        return settings_.assetsSettings.budget;
    }
    std::shared_ptr<ResourceLedger> resource_ledger() const {
        return resourceLedger_;
    }

    // Translates the given path to be relative to the configured storage
    // location.
    String to_storage_path(String const& path) const;

    // All of the Root member accessors are safe to call at any time after Root
    // initialization, if they are not loaded they will load before returning.

    [[nodiscard]] std::expected<AssetGraph, StarException> asset_graph();
    [[nodiscard]] std::expected<std::shared_ptr<Assets const>, StarException> assets() override;
    // Includes transactional hot reload and honors the bound read generation.
    [[nodiscard]] std::uint64_t assets_generation() const noexcept {
        return content_.publication();
    }
    [[nodiscard]] std::expected<std::shared_ptr<Configuration>, StarException> configuration();

    // Persistent services survive resource reloads and are borrowed until Root shutdown.
    [[nodiscard]] std::expected<std::reference_wrapper<ModStorage>, StarException> mod_storage() &;

    // Assigned IDs are immutable and remain valid until this Root is destroyed,
    // even after resource reloads or further source registrations.
    [[nodiscard]] std::expected<std::reference_wrapper<String const>, StarException>
    mod_storage_id(Assets const& assets, String const& sourcePath) &;

    [[nodiscard]] std::expected<std::shared_ptr<ObjectDatabase const>, StarException>
    object_database();
    [[nodiscard]] std::expected<std::shared_ptr<PlantDatabase const>, StarException>
    plant_database();
    [[nodiscard]] std::expected<std::shared_ptr<ProjectileDatabase const>, StarException>
    projectile_database();
    [[nodiscard]] std::expected<std::shared_ptr<MonsterDatabase const>, StarException>
    monster_database();
    [[nodiscard]] std::expected<std::shared_ptr<NpcDatabase const>, StarException> npc_database();
    [[nodiscard]] std::expected<std::shared_ptr<StagehandDatabase const>, StarException>
    stagehand_database();
    [[nodiscard]] std::expected<std::shared_ptr<VehicleDatabase const>, StarException>
    vehicle_database();
    [[nodiscard]] std::expected<std::shared_ptr<PlayerFactory const>, StarException>
    player_factory();
    [[nodiscard]] std::expected<std::shared_ptr<EntityFactory const>, StarException>
    entity_factory();
    [[nodiscard]] std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException>
    name_generator();
    [[nodiscard]] std::expected<std::shared_ptr<ItemDatabase const>, StarException> item_database();
    [[nodiscard]] std::expected<std::shared_ptr<MaterialDatabase const>, StarException>
    material_database();
    [[nodiscard]] std::expected<std::shared_ptr<TerrainDatabase const>, StarException>
    terrain_database();
    [[nodiscard]] std::expected<std::shared_ptr<BiomeDatabase const>, StarException>
    biome_database();
    [[nodiscard]] std::expected<std::shared_ptr<LiquidsDatabase const>, StarException>
    liquids_database();
    [[nodiscard]] std::expected<std::shared_ptr<StatusEffectDatabase const>, StarException>
    status_effect_database();
    [[nodiscard]] std::expected<std::shared_ptr<DamageDatabase const>, StarException>
    damage_database();
    [[nodiscard]] std::expected<std::shared_ptr<ParticleDatabase const>, StarException>
    particle_database();
    [[nodiscard]] std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException>
    effect_source_database();
    [[nodiscard]] std::expected<std::shared_ptr<FunctionDatabase const>, StarException>
    function_database();
    [[nodiscard]] std::expected<std::shared_ptr<TreasureDatabase const>, StarException>
    treasure_database();
    [[nodiscard]] std::expected<std::shared_ptr<DungeonDefinitions const>, StarException>
    dungeon_definitions();
    [[nodiscard]] std::expected<std::shared_ptr<TilesetDatabase const>, StarException>
    tileset_database();
    [[nodiscard]] std::expected<std::shared_ptr<StatisticsDatabase const>, StarException>
    statistics_database();
    [[nodiscard]] std::expected<std::shared_ptr<EmoteProcessor const>, StarException>
    emote_processor();
    [[nodiscard]] std::expected<std::shared_ptr<SpeciesDatabase const>, StarException>
    species_database();
    [[nodiscard]] std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException>
    image_metadata_database();
    [[nodiscard]] std::expected<std::shared_ptr<VersioningDatabase const>, StarException>
    versioning_database();
    [[nodiscard]] std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
    quest_template_database();
    [[nodiscard]] std::expected<std::shared_ptr<AiDatabase const>, StarException> ai_database();
    [[nodiscard]] std::expected<std::shared_ptr<TechDatabase const>, StarException> tech_database();
    [[nodiscard]] std::expected<std::shared_ptr<CodexDatabase const>, StarException>
    codex_database();
    [[nodiscard]] std::expected<std::shared_ptr<BehaviorDatabase const>, StarException>
    behavior_database();
    [[nodiscard]] std::expected<std::shared_ptr<TenantDatabase const>, StarException>
    tenant_database();
    [[nodiscard]] std::expected<std::shared_ptr<DanceDatabase const>, StarException>
    dance_database();
    [[nodiscard]] std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException>
    spawn_type_database();
    [[nodiscard]] std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
    radio_message_database();
    [[nodiscard]] std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
    collection_database();

    ContentRuntime& content() & noexcept {
        return content_;
    }

    EngineKernel& kernel() noexcept {
        return kernel_;
    }

    EngineKernel const& kernel() const noexcept {
        return kernel_;
    }

    Settings& settings();

    Logger& logger() {
        return logger_;
    }
    LogMap& log_map() {
        return logMap_;
    }
    SpatialLogger& spatial_logger() {
        return spatialLogger_;
    }
    RandomService& random() {
        return random_;
    }
    // Resource-cache jitter and presentation never consume gameplay randomness.
    RandomService& presentation_random() {
        return presentationRandom_;
    }
    GameTiming& timing() {
        return timing_;
    }
    curve25519::KeySet const& identity() const& {
        return *identity_;
    }
    curve25519::KeySet const& identity() const&& = delete;
    SongbookSynchronization& songbook_synchronization() {
        return songbookSynchronization_;
    }
    [[nodiscard]] std::expected<std::reference_wrapper<WorkerPool>, StarException> workers();
    [[nodiscard]] std::expected<bool, StarException> humanoid_head_rotation_enabled();
private:
    friend class ContentRuntime;
    friend class ContentTransaction;
    explicit Root(Settings settings);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<void, StarException>
    reload_resources_(std::optional<StringList> directories);

    // Serialize persistence against full configuration replacement.
    [[nodiscard]] std::expected<void, StarException> write_config_();

    // Services outlive the resource catalogs and all work borrowing them.
    Logger logger_;
    LogMap logMap_;
    SpatialLogger spatialLogger_;
    RandomService random_;
    RandomService presentationRandom_{0};
    GameTiming timing_;
    // Engaged before initialization starts any dependent work.
    std::optional<curve25519::KeySet> identity_;
    SongbookSynchronization songbookSynchronization_;
    ExecutionRuntime execution_;
    EngineKernel kernel_;

    Settings settings_;
    std::shared_ptr<ResourceLedger> resourceLedger_ = std::make_shared<ResourceLedger>();

    std::mutex modStorageMutex_;
    std::unique_ptr<ModStorage> modStorage_;
    std::unordered_map<std::string, String> modStorageIds_;
    // Views borrow immutable values in the node-based map above.
    std::unordered_set<std::string_view> modStorageUsedIds_;

    ListenerGroup reloadListeners_;
    ListenerGroup validators_;

    std::optional<String> lastWrittenConfigText_;
    std::weak_ptr<JsonObject const> lastSavedConfigRoot_;
    std::optional<std::uint64_t> savedConfigRevision_;
    std::optional<String> runtimeConfigFile_;

    ThreadFunction<void> maintenanceThread_;
    std::mutex maintenanceStopMutex_;
    std::condition_variable maintenanceStopCondition_;
    std::stop_source maintenanceStopSource_{std::nostopstate};

    std::mutex configurationMutex_;
    ContentRuntime content_;
};

}  // namespace Star

export module star.root;

export namespace Star {
using ::Star::ItemDatabase;
using ::Star::MaterialDatabase;
using ::Star::ObjectDatabase;
using ::Star::PlantDatabase;
using ::Star::ProjectileDatabase;
using ::Star::MonsterDatabase;
using ::Star::NpcDatabase;
using ::Star::StagehandDatabase;
using ::Star::VehicleDatabase;
using ::Star::PlayerFactory;
using ::Star::EntityFactory;
using ::Star::TerrainDatabase;
using ::Star::BiomeDatabase;
using ::Star::LiquidsDatabase;
using ::Star::StatusEffectDatabase;
using ::Star::DamageDatabase;
using ::Star::ParticleDatabase;
using ::Star::EffectSourceDatabase;
using ::Star::FunctionDatabase;
using ::Star::TreasureDatabase;
using ::Star::DungeonDefinitions;
using ::Star::TilesetDatabase;
using ::Star::StatisticsDatabase;
using ::Star::EmoteProcessor;
using ::Star::SpeciesDatabase;
using ::Star::ImageMetadataDatabase;
using ::Star::VersioningDatabase;
using ::Star::QuestTemplateDatabase;
using ::Star::AiDatabase;
using ::Star::TechDatabase;
using ::Star::CodexDatabase;
using ::Star::BehaviorDatabase;
using ::Star::TenantDatabase;
using ::Star::PatternedNameGenerator;
using ::Star::DanceDatabase;
using ::Star::SpawnTypeDatabase;
using ::Star::RadioMessageDatabase;
using ::Star::CollectionDatabase;
using ::Star::ModStorage;
using ::Star::AssetGraph;
using ::Star::EngineKernel;
using ::Star::Root;
using ::Star::ContentRuntime;
using ::Star::ContentSnapshot;
using ::Star::ContentBinding;
using ::Star::ReloadResult;
using ::Star::ReloadProgress;
using ::Star::ReloadPhase;
using ::Star::AssetGeneration;
using ::Star::ResourceSnapshot;
using ::Star::ResourceHandle;
using ::Star::ResourceLoadReport;
using ::Star::ResourceLoadRecord;
using ::Star::ResourceLoadStatus;
}  // namespace Star
