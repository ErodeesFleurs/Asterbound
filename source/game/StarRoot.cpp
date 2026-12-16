import std;
import star.root;
import star.content_runtime;
import star.persistence_runtime;
import star.configuration;
import star.assets;
import star.asset_graph;
import star.engine_kernel;
import star.execution;
import star.resource_loader;
import star.task;
import star.worker_pool;
import star.thread;
import star.logging;
import star.listener;
import star.curve25519;
import star.random;
import star.format;
import star.string;
import star.file;

namespace Star {

namespace {
unsigned const ROOT_MAINTENANCE_SLEEP = 5000;
constexpr unsigned ROOT_LOAD_THREADS = 4;
}  // namespace

Root::Root(Settings settings)
    : random_(0),
      execution_("Root CPU"),
      kernel_(logger_, execution_),
      settings_(std::move(settings)),
      persistence_(logger_, settings_.storageDirectory, settings_.defaultConfiguration,
                   settings_.runtimeConfigFile),
      content_(*this) {}

std::expected<std::unique_ptr<Root>, StarException> Root::create(Settings settings) {
    auto root = std::unique_ptr<Root>(new Root(std::move(settings)));
    auto initialized = root->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return root;
}

std::expected<void, StarException> Root::initialize_() {
    auto identity = curve25519::KeySet::create();
    if (!identity)
        return std::unexpected(std::move(identity.error()));
    identity_.emplace(std::move(*identity));
    auto random = random_.seed();
    if (!random)
        return std::unexpected(std::move(random.error()));
    if (auto storage = persistence_.initialize(); !storage)
        return std::unexpected(std::move(storage.error()));

    if (settings_.logFile) {
        String logFile =
            File::relative_to(settings_.logDirectory.value_or(settings_.storageDirectory),
                              *settings_.logFile);
        String oldLogDirectory =
            settings_.logDirectory.value_or(File::relative_to(settings_.storageDirectory, "logs"));
        auto logDirectoryExists = File::is_directory(oldLogDirectory);
        if (!logDirectoryExists)
            return std::unexpected(std::move(logDirectoryExists.error()));
        if (!*logDirectoryExists) {
            auto made = File::create_directory(oldLogDirectory);
            if (!made)
                return std::unexpected(std::move(made.error()));
        }

        auto backupFile = File::relative_to(oldLogDirectory, *settings_.logFile);
        auto backup = File::backup_file_in_sequence(logFile, backupFile, settings_.logFileBackups);
        if (!backup)
            return std::unexpected(std::move(backup.error()));
        auto sink =
            FileLogSink::create(logFile, settings_.logLevel, true, settings_.logFileSizeLimit,
                                settings_.logFileBackups, std::move(backupFile));
        if (!sink)
            return std::unexpected(std::move(sink.error()));
        logger_.add_sink(std::move(*sink));
    }
    logger_.set_stdout_level(settings_.logLevel);

    if (settings_.quiet)
        logger_.remove_stdout_sink();

    auto preparing = logger_.info("Root: Preparing...");
    if (!preparing)
        return std::unexpected(std::move(preparing.error()));

    maintenanceStopSource_ = std::stop_source{};
    auto maintenance =
        Thread::invoke("Root::maintenanceMain",
                       [this, stopToken = maintenanceStopSource_.get_token()]()
                           -> std::expected<void, StarException> {
                           std::unique_lock locker(maintenanceStopMutex_);
                           while (!stopToken.stop_requested()) {
                               reloadListeners_.prune();

                               content_.cleanup_();

                               if (settings_.mixRandomEntropy) {
                                   auto entropy = random_.mix_seed();
                                   if (!entropy)
                                       return std::unexpected(std::move(entropy.error()));
                               }

                               {
                                   auto persistence = persistence_.lock_configuration();
                                   auto binding = content_.pin();
                                   auto written = persistence.write_config(
                                       content_.configuration_slot_().snapshot());
                                   if (!written)
                                       return std::unexpected(std::move(written.error()));
                               }

                               auto const deadline =
                                   std::chrono::steady_clock::now() +
                                   std::chrono::milliseconds(ROOT_MAINTENANCE_SLEEP);
                               do {
                                   auto wakeup =
                                       settings_.assetsSettings.autoReload
                                           ? std::min(deadline, std::chrono::steady_clock::now() +
                                                                    std::chrono::milliseconds(100))
                                           : deadline;
                                   maintenanceStopCondition_.wait_until(locker, wakeup);
                                   if (stopToken.stop_requested())
                                       break;
                                   if (settings_.assetsSettings.autoReload)
                                       content_.poll_changes_();
                               } while (std::chrono::steady_clock::now() < deadline);
                           }
                           return {};
                       });
    if (!maintenance)
        return std::unexpected(std::move(maintenance.error()));
    maintenanceThread_ = std::move(*maintenance);

    return logger_.info("Root: Done preparing Root.");
}

Root::~Root() {
    content_.shutdown_();
    if (auto logged = logger_.info("Root: Shutting down Root"); !logged)
        EmergencyLog::error("Root: Shutdown log failed: {}",
                            Star::output_exception(logged.error(), true));

    {
        std::lock_guard locker(maintenanceStopMutex_);
        maintenanceStopSource_.request_stop();
        maintenanceStopCondition_.notify_one();
    }
    if (maintenanceThread_) {
        if (auto finished = maintenanceThread_.finish(); !finished)
            EmergencyLog::error("Root: Maintenance failed during shutdown: {}",
                                Star::output_exception(finished.error(), true));
    }
    if (auto finished = execution_.finish(); !finished)
        EmergencyLog::error("Root: Worker shutdown failed: {}",
                            Star::output_exception(finished.error(), true));

    reloadListeners_.clear();
    validators_.clear();

    {
        auto persistence = persistence_.lock_configuration();
        auto binding = content_.pin();
        if (auto written = persistence.write_config(content_.configuration_slot_().snapshot());
            !written)
            EmergencyLog::error("Root: Could not write configuration during shutdown: {}",
                                Star::output_exception(written.error(), true));
    }

    persistence_.shutdown();
}

std::expected<void, StarException> Root::reload() {
    return reload_resources_({});
}

std::expected<void, StarException> Root::reload_changed(StringList const& paths) {
    return content_.replace_({}, paths, false);
}

Task<ReloadResult> Root::reload_async(std::optional<StringList> paths) {
    return content_.reload_async_(std::move(paths));
}

std::expected<void, StarException> Root::reload_resources_(std::optional<StringList> directories) {
    logger_.reset_exception_repeats();
    auto logged = logger_.info("Root: Reloading from disk");
    if (!logged)
        return std::unexpected(std::move(logged.error()));

    return content_.replace_(std::move(directories), {}, true);
}

std::expected<void, StarException> Root::load_mods(StringList directories, bool reloadNow) {
    if (reloadNow)
        return reload_resources_(std::move(directories));
    if (content_.validating())
        return std::unexpected(StarException("Cannot stage mods during validation"));
    content_.stage_(std::move(directories));
    return {};
}

std::expected<void, StarException> Root::fully_load() {
    return Loading(*this).finish();
}

Root::Loading::Loading(Root& root)
    : runtime_("Root::fully_load", ROOT_LOAD_THREADS),
      result_(run_(root.content().capture(), root.logger())) {}

bool Root::Loading::done() const {
    return result_.done();
}

void Root::Loading::request_stop() const {
    if (scope_)
        scope_->request_stop();
}

std::optional<std::reference_wrapper<ResourceLoadReport const>> Root::Loading::report() const& {
    if (!done())
        return {};
    return std::cref(report_);
}

std::expected<void, StarException> Root::Loading::finish() {
    if (!done()) {
        auto scheduler = runtime_.scheduler();
        if (!scheduler)
            return std::unexpected(std::move(scheduler.error()));
        if (scheduler->is_current())
            return std::unexpected(StarException("Cannot wait for a load from its own worker"));
    }
    // Joining closes admission. Wait for the entire graph, then drain the
    // last receiver and its captures before releasing the worker domain.
    auto result = result_.get();
    if (scope_) {
        if (auto joined = scope_->join(); !joined && result)
            result = std::unexpected(std::move(joined.error()));
    }
    if (auto finished = runtime_.finish(); !finished && result)
        result = std::unexpected(std::move(finished.error()));
    return result;
}

Task<void> Root::Loading::run_(ContentSnapshot snapshot, Logger& logger) {
    auto const startedAt = std::chrono::steady_clock::now();
    // Callers may already be on the shared CPU pool.
    auto scheduler = runtime_.scheduler();
    if (!scheduler)
        co_return std::unexpected(std::move(scheduler.error()));
    auto& scope = scope_.emplace(*scheduler);
    // Both the graph and its continuation own the selected generation. The
    // continuation can run on a different thread from the submitting caller.
    auto loaded = co_await load_resources(scope, {snapshot}, report_);
    if (!loaded)
        co_return std::unexpected(std::move(loaded.error()));
    auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt);
    auto logged = logger.info("Root: Loaded everything in {} seconds", elapsed.count());
    if (!logged)
        co_return std::unexpected(std::move(logged.error()));

    auto assets = snapshot.get<Assets>();
    if (!assets)
        co_return std::unexpected(std::move(assets.error()));
    (*assets)->clear_cache();
    co_return TaskResult<void>{};
}

ListenerSubscription Root::subscribe_reload(std::weak_ptr<Listener> reloadListener) {
    return reloadListeners_.subscribe(std::move(reloadListener));
}

ListenerSubscription Root::subscribe_validation(std::weak_ptr<Listener> validator) {
    return validators_.subscribe(std::move(validator));
}

std::expected<void, StarException> Root::hot_reload() {
    return content_.replace_({}, {}, false);
}

String Root::to_storage_path(String const& path) const {
    return persistence_.to_storage_path(path);
}

std::expected<std::shared_ptr<Assets const>, StarException> Root::assets() {
    return content_.get<Assets>();
}

std::expected<AssetGraph, StarException> Root::asset_graph() {
    return content_.asset_graph();
}

std::expected<std::reference_wrapper<ModStorage>, StarException> Root::mod_storage() & {
    return persistence_.mod_storage();
}

std::expected<std::reference_wrapper<String const>, StarException>
Root::mod_storage_id(Assets const& assets, String const& sourcePath) & {
    return persistence_.mod_storage_id(assets, sourcePath,
                                       [this]() -> PersistenceRuntime::ProvisionalIds {
                                           if (content_.validating())
                                               return std::ref(content_.provisional_ids_());
                                           return {};
                                       });
}

std::expected<std::shared_ptr<Configuration>, StarException> Root::configuration() {
    auto binding = content_.pin();
    return persistence_.configuration(content_.configuration_slot_());
}

Root::Settings& Root::settings() {
    return settings_;
}

std::expected<std::reference_wrapper<WorkerPool>, StarException> Root::workers() {
    return execution_.workers();
}

std::expected<bool, StarException> Root::humanoid_head_rotation_enabled() {
    auto config = configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->humanoid_head_rotation_enabled();
}

}  // namespace Star
