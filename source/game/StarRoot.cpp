import std;
import star.root;
import star.content_runtime;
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
import star.json;
import star.string;
import star.string_view;
import star.list;
import star.ordered_map;
import star.byte_array;
import star.encode;
import star.file;
import star.sha256;
import star.mod_storage;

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
    if (settings_.runtimeConfigFile)
        runtimeConfigFile_ = to_storage_path(*settings_.runtimeConfigFile);

    auto storageExists = File::is_directory(settings_.storageDirectory);
    if (!storageExists)
        return std::unexpected(std::move(storageExists.error()));
    if (!*storageExists) {
        auto made = File::create_directory(settings_.storageDirectory);
        if (!made)
            return std::unexpected(std::move(made.error()));
    }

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
                                   std::lock_guard locker(configurationMutex_);
                                   auto written = write_config_();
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
        std::lock_guard lock(configurationMutex_);
        if (auto written = write_config_(); !written)
            EmergencyLog::error("Root: Could not write configuration during shutdown: {}",
                                Star::output_exception(written.error(), true));
    }

    modStorage_.reset();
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
      result_(run_(root)) {}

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

Task<void> Root::Loading::run_(Root& root) {
    auto const startedAt = std::chrono::steady_clock::now();
    // Callers may already be on the shared CPU pool.
    auto scheduler = runtime_.scheduler();
    if (!scheduler)
        co_return std::unexpected(std::move(scheduler.error()));
    auto& scope = scope_.emplace(*scheduler);
    auto snapshot = root.content().capture();
    auto loaded = co_await load_resources(scope, {snapshot}, report_);
    if (!loaded)
        co_return std::unexpected(std::move(loaded.error()));
    auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt);
    auto logged = root.logger_.info("Root: Loaded everything in {} seconds", elapsed.count());
    if (!logged)
        co_return std::unexpected(std::move(logged.error()));

    auto binding = snapshot.bind();
    root.content_.clear_asset_cache_();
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
    return File::relative_to(settings_.storageDirectory, File::convert_dir_separators(path));
}

std::expected<std::shared_ptr<Assets const>, StarException> Root::assets() {
    return content_.get<Assets>();
}

std::expected<AssetGraph, StarException> Root::asset_graph() {
    return content_.asset_graph();
}

std::expected<std::reference_wrapper<ModStorage>, StarException> Root::mod_storage() & {
    std::lock_guard lock(modStorageMutex_);
    if (!modStorage_) {
        auto storage = ModStorage::create(logger_, to_storage_path("modstorage"));
        if (!storage)
            return std::unexpected(std::move(storage.error()));
        modStorage_ = std::move(*storage);
    }
    return std::ref(*modStorage_);
}

std::expected<std::reference_wrapper<String const>, StarException>
Root::mod_storage_id(Assets const& assets, String const& sourcePath) & {
    std::lock_guard lock(modStorageMutex_);
    if (auto id = modStorageIds_.find(sourcePath.utf8()); id != modStorageIds_.end())
        return std::cref(id->second);

    auto validating = content_.validating();
    auto& ids = validating ? content_.provisional_ids_() : modStorageIds_;
    if (validating)
        if (auto it = ids.find(sourcePath.utf8()); it != ids.end())
            return std::cref(it->second);
    std::unordered_set<std::string_view> provisional;
    auto used = [&](String const& name) {
        return modStorageUsedIds_.contains(name.utf8()) || provisional.contains(name.utf8());
    };

    auto paths = assets.asset_sources();
    if (std::ranges::find(paths, sourcePath) == paths.end())
        return std::unexpected(StarException("Mod storage source is not loaded"));

    // Reserve natural names before assigning generated names, so a duplicate's
    // suffix cannot take another loaded source's real metadata name.
    std::vector<std::pair<String, String>> sources;
    sources.reserve(paths.size());
    for (auto& path : paths) {
        auto metadata = assets.asset_source_metadata(path);
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        String name = File::base_name(path);
        if (auto value = metadata->find_ref("name");
            value && value->get().is_type(Json::Type::String)) {
            auto named = value->get().to_string();
            if (!named)
                return std::unexpected(std::move(named.error()));
            if (!named->empty())
                name = std::move(*named);
        }
        sources.emplace_back(std::move(path), std::move(name));
    }
    std::unordered_set<std::string_view> naturalNames;
    naturalNames.reserve(sources.size());
    for (auto const& source : sources)
        naturalNames.insert(source.second.utf8());

    for (auto const& [path, name] : sources) {
        if (modStorageIds_.contains(path.utf8()))
            continue;
        String id = name;
        if (used(id)) {
            auto base = Star::format("{} ({})", name, File::base_name(path));
            id = base;
            if (used(id) || naturalNames.contains(id.utf8())) {
                auto digest = hex_encode(sha256(path));
                id = Star::format("{} [{}]", base, digest);
                for (std::size_t suffix = 1; used(id) || naturalNames.contains(id.utf8()); ++suffix)
                    id = Star::format("{} [{}:{}]", base, digest, suffix);
            }
        }
        auto entry = ids.emplace(path.utf8(), std::move(id)).first;
        (validating ? provisional : modStorageUsedIds_).insert(entry->second.utf8());
    }
    return std::cref(ids.at(sourcePath.utf8()));
}

std::expected<std::shared_ptr<Configuration>, StarException> Root::configuration() {
    auto binding = content_.pin();
    auto& slot = content_.configuration_slot_();
    auto ticket = slot.failures.load(std::memory_order_acquire);
    std::lock_guard lock(slot.mutex);
    return slot
        .load_locked(logger_, ticket,
                     [this]() -> std::expected<std::shared_ptr<Configuration>, StarException> {
                         Json currentConfig = settings_.defaultConfiguration;
                         if (runtimeConfigFile_) {
                             auto exists = File::is_regular_file(*runtimeConfigFile_);
                             if (!exists)
                                 return std::unexpected(std::move(exists.error()));
                             if (!*exists) {
                                 auto logged =
                                     logger_.info("Root: no runtime config file, creating new "
                                                  "default runtime config");
                                 if (!logged)
                                     return std::unexpected(std::move(logged.error()));
                             } else {
                                 auto readConfiguration =
                                     [this]() -> std::expected<Json, StarException> {
                                     auto contents = File::read_file_string(*runtimeConfigFile_);
                                     if (!contents)
                                         return std::unexpected(std::move(contents.error()));
                                     auto parsed = Json::parse_json(*contents);
                                     if (!parsed)
                                         return std::unexpected(std::move(parsed.error()));
                                     if (!parsed->is_type(Json::Type::Object))
                                         return std::unexpected(ConfigurationException(
                                             "User config is not of JSON type Object"));
                                     auto version = parsed->get("configurationVersion", {});
                                     if (!version)
                                         return std::unexpected(std::move(version.error()));
                                     auto defaultVersion =
                                         settings_.defaultConfiguration.get("configurationVersion",
                                                                            {});
                                     if (!defaultVersion)
                                         return std::unexpected(std::move(defaultVersion.error()));
                                     if (*version != *defaultVersion)
                                         return std::unexpected(ConfigurationException(
                                             "User config version does not match default "
                                             "config version"));
                                     auto config = parsed->to_object();
                                     if (!config)
                                         return std::unexpected(std::move(config.error()));
                                     auto defaults = settings_.defaultConfiguration.object_ptr();
                                     if (!defaults)
                                         return std::unexpected(std::move(defaults.error()));
                                     for (auto const& entry : **defaults) {
                                         if (!config->contains(entry.first))
                                             config->insert(entry.first, entry.second);
                                     }
                                     return Json(std::move(*config));
                                 };
                                 auto loaded = readConfiguration();
                                 if (loaded) {
                                     currentConfig = std::move(*loaded);
                                 } else {
                                     auto logged =
                                         logger_.warn_exception(Star::format("Root: Failed to load "
                                                                             "user configuration "
                                                                             "file {}, resetting "
                                                                             "user config",
                                                                             *runtimeConfigFile_),
                                                                ExceptionDiagnostic(
                                                                    loaded.error()));
                                     if (!logged)
                                         return std::unexpected(std::move(logged.error()));
                                     auto backup = File::rename(*runtimeConfigFile_,
                                                                *runtimeConfigFile_ + ".old");
                                     if (!backup)
                                         return std::unexpected(std::move(backup.error()));
                                 }
                             }
                         }
                         return std::make_shared<Configuration>(settings_.defaultConfiguration,
                                                                std::move(currentConfig));
                     });
}

std::expected<std::shared_ptr<ObjectDatabase const>, StarException> Root::object_database() {
    return content_.get<ObjectDatabase>();
}

std::expected<std::shared_ptr<PlantDatabase const>, StarException> Root::plant_database() {
    return content_.get<PlantDatabase>();
}

std::expected<std::shared_ptr<ProjectileDatabase const>, StarException>
Root::projectile_database() {
    return content_.get<ProjectileDatabase>();
}

std::expected<std::shared_ptr<MonsterDatabase const>, StarException> Root::monster_database() {
    return content_.get<MonsterDatabase>();
}

std::expected<std::shared_ptr<NpcDatabase const>, StarException> Root::npc_database() {
    return content_.get<NpcDatabase>();
}

std::expected<std::shared_ptr<StagehandDatabase const>, StarException> Root::stagehand_database() {
    return content_.get<StagehandDatabase>();
}

std::expected<std::shared_ptr<VehicleDatabase const>, StarException> Root::vehicle_database() {
    return content_.get<VehicleDatabase>();
}

std::expected<std::shared_ptr<PlayerFactory const>, StarException> Root::player_factory() {
    return content_.get<PlayerFactory>();
}

std::expected<std::shared_ptr<EntityFactory const>, StarException> Root::entity_factory() {
    return content_.get<EntityFactory>();
}

std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException> Root::name_generator() {
    return content_.get<PatternedNameGenerator>();
}

std::expected<std::shared_ptr<ItemDatabase const>, StarException> Root::item_database() {
    return content_.get<ItemDatabase>();
}

std::expected<std::shared_ptr<MaterialDatabase const>, StarException> Root::material_database() {
    return content_.get<MaterialDatabase>();
}

std::expected<std::shared_ptr<TerrainDatabase const>, StarException> Root::terrain_database() {
    return content_.get<TerrainDatabase>();
}

std::expected<std::shared_ptr<BiomeDatabase const>, StarException> Root::biome_database() {
    return content_.get<BiomeDatabase>();
}

std::expected<std::shared_ptr<LiquidsDatabase const>, StarException> Root::liquids_database() {
    return content_.get<LiquidsDatabase>();
}

std::expected<std::shared_ptr<StatusEffectDatabase const>, StarException>
Root::status_effect_database() {
    return content_.get<StatusEffectDatabase>();
}

std::expected<std::shared_ptr<DamageDatabase const>, StarException> Root::damage_database() {
    return content_.get<DamageDatabase>();
}

std::expected<std::shared_ptr<ParticleDatabase const>, StarException> Root::particle_database() {
    return content_.get<ParticleDatabase>();
}

std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException>
Root::effect_source_database() {
    return content_.get<EffectSourceDatabase>();
}

std::expected<std::shared_ptr<FunctionDatabase const>, StarException> Root::function_database() {
    return content_.get<FunctionDatabase>();
}

std::expected<std::shared_ptr<TreasureDatabase const>, StarException> Root::treasure_database() {
    return content_.get<TreasureDatabase>();
}

std::expected<std::shared_ptr<DungeonDefinitions const>, StarException>
Root::dungeon_definitions() {
    return content_.get<DungeonDefinitions>();
}

std::expected<std::shared_ptr<TilesetDatabase const>, StarException> Root::tileset_database() {
    return content_.get<TilesetDatabase>();
}

std::expected<std::shared_ptr<StatisticsDatabase const>, StarException>
Root::statistics_database() {
    return content_.get<StatisticsDatabase>();
}

std::expected<std::shared_ptr<EmoteProcessor const>, StarException> Root::emote_processor() {
    return content_.get<EmoteProcessor>();
}

std::expected<std::shared_ptr<SpeciesDatabase const>, StarException> Root::species_database() {
    return content_.get<SpeciesDatabase>();
}

std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException>
Root::image_metadata_database() {
    return content_.get<ImageMetadataDatabase>();
}

std::expected<std::shared_ptr<VersioningDatabase const>, StarException>
Root::versioning_database() {
    return content_.get<VersioningDatabase>();
}

std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
Root::quest_template_database() {
    return content_.get<QuestTemplateDatabase>();
}

std::expected<std::shared_ptr<AiDatabase const>, StarException> Root::ai_database() {
    return content_.get<AiDatabase>();
}

std::expected<std::shared_ptr<TechDatabase const>, StarException> Root::tech_database() {
    return content_.get<TechDatabase>();
}

std::expected<std::shared_ptr<CodexDatabase const>, StarException> Root::codex_database() {
    return content_.get<CodexDatabase>();
}

std::expected<std::shared_ptr<BehaviorDatabase const>, StarException> Root::behavior_database() {
    return content_.get<BehaviorDatabase>();
}

std::expected<std::shared_ptr<TenantDatabase const>, StarException> Root::tenant_database() {
    return content_.get<TenantDatabase>();
}

std::expected<std::shared_ptr<DanceDatabase const>, StarException> Root::dance_database() {
    return content_.get<DanceDatabase>();
}

std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException> Root::spawn_type_database() {
    return content_.get<SpawnTypeDatabase>();
}

std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
Root::radio_message_database() {
    return content_.get<RadioMessageDatabase>();
}

std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
Root::collection_database() {
    return content_.get<CollectionDatabase>();
}

Root::Settings& Root::settings() {
    return settings_;
}

std::expected<void, StarException> Root::write_config_() {
    auto binding = content_.pin();
    auto config = content_.configuration_slot_().snapshot();
    if (!runtimeConfigFile_ || !config)
        return {};
    auto snapshot = config->snapshot();
    if (savedConfigRevision_ == snapshot.revision)
        return {};

    auto root = snapshot.value.object_ptr();
    if (!root)
        return std::unexpected(std::move(root.error()));
    if (*root == lastSavedConfigRoot_.lock()) {
        savedConfigRevision_ = snapshot.revision;
        return {};
    }
    // Numeric equality does not imply identical persisted tokens (e.g. 1e+15).
    auto contents = snapshot.value.print_json(2, true);
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    if (!lastWrittenConfigText_ || *lastWrittenConfigText_ != *contents) {
        auto logged =
            logger_.info("Root: Writing runtime configuration to '{}'", *runtimeConfigFile_);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        auto written = File::overwrite_file_with_rename(*contents, *runtimeConfigFile_);
        if (!written)
            return std::unexpected(std::move(written.error()));
        lastWrittenConfigText_ = std::move(*contents);
    }
    lastSavedConfigRoot_ = *root;
    savedConfigRevision_ = snapshot.revision;
    return {};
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
