module;
import std;
import star.format;
import star.string;
import star.json;
import star.thread;
import star.logging;
import star.listener;
import star.assets;
import star.asset_graph;
import star.content_runtime;
import star.persistence_runtime;
import star.root_base;
import star.engine_kernel;
import star.execution;
import star.simulation_batches;
import star.resource_loader;
import star.resource_budget;
import star.task;
import star.random;
import star.game_types;
import star.curve25519;
import star.songbook;
import star.worker_pool;

namespace Star {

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
        Task<void> run_(ContentSnapshot snapshot, Logger& logger);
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
    [[nodiscard]] SimulationBatches simulation_batches() const& {
        return SimulationBatches(kernel_.execution());
    }
    SimulationBatches simulation_batches() const&& = delete;
    [[nodiscard]] std::expected<bool, StarException> humanoid_head_rotation_enabled();
private:
    friend class ContentRuntime;
    friend class ContentTransaction;
    friend struct WorldServices;
    explicit Root(Settings settings);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<void, StarException>
    reload_resources_(std::optional<StringList> directories);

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

    PersistenceRuntime persistence_;
    ListenerGroup reloadListeners_;
    ListenerGroup validators_;

    ThreadFunction<void> maintenanceThread_;
    std::mutex maintenanceStopMutex_;
    std::condition_variable maintenanceStopCondition_;
    std::stop_source maintenanceStopSource_{std::nostopstate};

    ContentRuntime content_;
};

}  // namespace Star

export module star.root;

export namespace Star {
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
