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
import star.root_base;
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

template <typename T>
concept root_resource_type = std::is_class_v<T>;

template <typename Factory, typename T>
concept root_resource_factory_for = requires(Factory&& factory) {
    {
        std::forward<Factory>(factory)()
    } -> std::same_as<std::expected<std::shared_ptr<T>, StarException>>;
};

template <typename T>
concept root_resource_cleanup = requires(T& resource) {
    { resource.cleanup() } -> std::same_as<void>;
};

// Instance-owned configuration, assets, factories, and databases.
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
        bool mix_random_entropy = true;
    };

    // Initializes the starbound root object and does the initial load.  All of
    // the Root members will be just in time loaded as they are accessed, unless
    // fully_load is called beforehand.
    [[nodiscard]] static std::expected<std::unique_ptr<Root>, StarException>
    create(Settings settings);

    Root(Root const&) = delete;
    Root& operator=(Root const&) = delete;

    ~Root() override;

    // Clears existing Root members, allowing them to be loaded fresh from disk.
    [[nodiscard]] std::expected<void, StarException> reload();

    // Stage mod directories for the next asset build. With reload enabled, replace
    // the directories and invalidate all catalog slots at the same publication point.
    [[nodiscard]] std::expected<void, StarException> load_mods(StringList directories,
                                                               bool reload_now = true);

    // Ensures all Root members are loaded without waiting for them to be auto
    // loaded.
    [[nodiscard]] std::expected<void, StarException> fully_load();

    // Callbacks run synchronously on the reload/hotReload caller, not on the
    // maintenance thread. Retain the subscription; owners of raw-this callbacks
    // must disconnect before tearing down any state used by the callback.
    [[nodiscard]] ListenerSubscription subscribe_reload(std::weak_ptr<Listener> reload_listener);

    [[nodiscard]] std::expected<void, StarException> hotReload();

    // Translates the given path to be relative to the configured storage
    // location.
    String toStoragePath(String const& path) const;

    // All of the Root member accessors are safe to call at any time after Root
    // initialization, if they are not loaded they will load before returning.

    [[nodiscard]] std::expected<std::shared_ptr<Assets const>, StarException> assets() override;
    [[nodiscard]] std::expected<std::shared_ptr<Configuration>, StarException>
    configuration() override;

    // Persistent services survive resource reloads and are borrowed until Root shutdown.
    [[nodiscard]] std::expected<std::reference_wrapper<ModStorage>, StarException> mod_storage() &;

    // Assigned IDs are immutable and remain valid until this Root is destroyed,
    // even after resource reloads or further source registrations.
    [[nodiscard]] std::expected<std::reference_wrapper<String const>, StarException>
    mod_storage_id(Assets const& assets, String const& source_path) &;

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
    vehicleDatabase();
    [[nodiscard]] std::expected<std::shared_ptr<PlayerFactory const>, StarException>
    player_factory();
    [[nodiscard]] std::expected<std::shared_ptr<EntityFactory const>, StarException>
    entity_factory();
    [[nodiscard]] std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException>
    name_generator();
    [[nodiscard]] std::expected<std::shared_ptr<ItemDatabase const>, StarException> itemDatabase();
    [[nodiscard]] std::expected<std::shared_ptr<MaterialDatabase const>, StarException>
    material_database();
    [[nodiscard]] std::expected<std::shared_ptr<TerrainDatabase const>, StarException>
    terrainDatabase();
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
    treasureDatabase();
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
    versioningDatabase();
    [[nodiscard]] std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
    quest_template_database();
    [[nodiscard]] std::expected<std::shared_ptr<AiDatabase const>, StarException> ai_database();
    [[nodiscard]] std::expected<std::shared_ptr<TechDatabase const>, StarException> tech_database();
    [[nodiscard]] std::expected<std::shared_ptr<CodexDatabase const>, StarException>
    codex_database();
    [[nodiscard]] std::expected<std::shared_ptr<BehaviorDatabase const>, StarException>
    behavior_database();
    [[nodiscard]] std::expected<std::shared_ptr<TenantDatabase const>, StarException>
    tenantDatabase();
    [[nodiscard]] std::expected<std::shared_ptr<DanceDatabase const>, StarException>
    dance_database();
    [[nodiscard]] std::uint64_t dance_database_generation() const noexcept {
        return m_dance_database_generation.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException>
    spawn_type_database();
    [[nodiscard]] std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
    radio_message_database();
    [[nodiscard]] std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
    collection_database();

    Settings& settings();

    Logger& logger() {
        return m_logger;
    }
    LogMap& logMap() {
        return m_logMap;
    }
    SpatialLogger& spatialLogger() {
        return m_spatialLogger;
    }
    RandomService& random() {
        return m_random;
    }
    // Resource-cache jitter and presentation never consume gameplay randomness.
    RandomService& presentationRandom() {
        return m_presentationRandom;
    }
    GameTiming& timing() {
        return m_timing;
    }
    curve25519::KeySet const& identity() const& {
        return *m_identity;
    }
    curve25519::KeySet const& identity() const&& = delete;
    SongbookSynchronization& songbook_synchronization() {
        return m_songbook_synchronization;
    }
    [[nodiscard]] std::expected<std::reference_wrapper<WorkerPool>, StarException> workers();
    [[nodiscard]] std::expected<bool, StarException> humanoid_head_rotation_enabled();
private:
    explicit Root(Settings settings);
    [[nodiscard]] std::expected<void, StarException> initialize();
    [[nodiscard]] std::expected<void, StarException>
    reload_resources(std::optional<StringList> directories);

    template <root_resource_type T>
    struct ResourceSlot {
        std::mutex mutex;
        std::shared_ptr<T> value;

        [[nodiscard]] std::shared_ptr<T> snapshot() {
            std::lock_guard lock(mutex);
            return value;
        }
    };

    template <root_resource_type T>
    requires requires(Root& root) {
        { T::create(root) } -> std::same_as<std::expected<std::shared_ptr<T>, StarException>>;
    }
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    load_resource(ResourceSlot<T>& slot, std::string_view name);

    template <root_resource_type T, root_resource_factory_for<T> Factory>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    load_resource(ResourceSlot<T>& slot, std::string_view name, Factory&& factory);

    // Requires slot.mutex.
    template <root_resource_type T, root_resource_factory_for<T> Factory>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    load_resource_locked(ResourceSlot<T>& slot, std::string_view name, Factory&& factory);

    template <root_resource_cleanup T>
    static void cleanup_resource(ResourceSlot<T>& slot);

    // Requires m_configuration.mutex.
    [[nodiscard]] std::expected<void, StarException> write_config();

    // Services outlive the resource catalogs and all work borrowing them.
    Logger m_logger;
    LogMap m_logMap;
    SpatialLogger m_spatialLogger;
    RandomService m_random;
    RandomService m_presentationRandom{0};
    GameTiming m_timing;
    // Engaged before initialization starts any dependent work.
    std::optional<curve25519::KeySet> m_identity;
    SongbookSynchronization m_songbook_synchronization;
    WorkerPool m_workers;
    std::mutex m_workersStartMutex;
    bool m_workersStarted = false;

    Settings m_settings;

    // Both protected by m_assets.mutex; a cold builder must not publish a policy
    // read from a Configuration retired while it was acquiring the asset slot.
    StringList m_mod_directories;
    std::uint64_t m_assets_generation = 0;

    std::mutex m_mod_storage_mutex;
    std::unique_ptr<ModStorage> m_mod_storage;
    std::unordered_map<std::string, String> m_mod_storage_ids;
    // Views borrow immutable values in the node-based map above.
    std::unordered_set<std::string_view> m_mod_storage_used_ids;

    ListenerGroup m_reload_listeners;

    Json m_last_runtime_config;
    std::optional<std::uint64_t> m_saved_config_revision;
    std::optional<String> m_runtimeConfigFile;

    ThreadFunction<void> m_maintenanceThread;
    std::mutex m_maintenanceStopMutex;
    std::condition_variable m_maintenanceStopCondition;
    std::stop_source m_maintenanceStopSource{std::nostopstate};

    ResourceSlot<Assets> m_assets;
    ResourceSlot<Configuration> m_configuration;
    ResourceSlot<ObjectDatabase> m_object_database;
    ResourceSlot<PlantDatabase> m_plant_database;
    ResourceSlot<ProjectileDatabase> m_projectile_database;
    ResourceSlot<MonsterDatabase> m_monster_database;
    ResourceSlot<NpcDatabase> m_npc_database;
    ResourceSlot<StagehandDatabase> m_stagehand_database;
    ResourceSlot<VehicleDatabase> m_vehicle_database;
    ResourceSlot<PlayerFactory> m_player_factory;
    ResourceSlot<EntityFactory> m_entity_factory;
    ResourceSlot<PatternedNameGenerator> m_name_generator;
    ResourceSlot<ItemDatabase> m_item_database;
    ResourceSlot<MaterialDatabase> m_material_database;
    ResourceSlot<TerrainDatabase> m_terrain_database;
    ResourceSlot<BiomeDatabase> m_biome_database;
    ResourceSlot<LiquidsDatabase> m_liquids_database;
    ResourceSlot<StatusEffectDatabase> m_status_effect_database;
    ResourceSlot<DamageDatabase> m_damage_database;
    ResourceSlot<ParticleDatabase> m_particle_database;
    ResourceSlot<EffectSourceDatabase> m_effect_source_database;
    ResourceSlot<FunctionDatabase> m_function_database;
    ResourceSlot<TreasureDatabase> m_treasure_database;
    ResourceSlot<DungeonDefinitions> dungeon_definitions_;
    ResourceSlot<TilesetDatabase> tileset_database_;
    ResourceSlot<StatisticsDatabase> m_statistics_database;
    ResourceSlot<EmoteProcessor> emote_processor_;
    ResourceSlot<SpeciesDatabase> m_species_database;
    ResourceSlot<ImageMetadataDatabase> m_image_metadata_database;
    ResourceSlot<VersioningDatabase> m_versioning_database;
    ResourceSlot<QuestTemplateDatabase> m_quest_template_database;
    ResourceSlot<AiDatabase> m_ai_database;
    ResourceSlot<TechDatabase> m_tech_database;
    ResourceSlot<CodexDatabase> m_codex_database;
    ResourceSlot<BehaviorDatabase> m_behavior_database;
    ResourceSlot<TenantDatabase> m_tenant_database;
    ResourceSlot<DanceDatabase> m_dance_database;
    std::atomic<std::uint64_t> m_dance_database_generation{0};

    ResourceSlot<SpawnTypeDatabase> m_spawn_type_database;
    ResourceSlot<RadioMessageDatabase> m_radio_message_database;
    ResourceSlot<CollectionDatabase> m_collection_database;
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
using ::Star::Root;
using ::Star::root_resource_type;
using ::Star::root_resource_factory_for;
using ::Star::root_resource_cleanup;
}  // namespace Star
