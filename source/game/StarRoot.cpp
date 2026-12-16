import star.json;
import star.json_extra;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.random;
import star.curve25519;
import star.ttl_cache;
import star.casting;
import star.game_types;
import star.strong_typedef;
import star.rpc_promise;
import star.bi_map;
import star.a_star;
import star.data_stream;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.file;
import star.string;
import star.byte_array;
import star.encode;
import star.sha256;
import star.mod_storage;
import std;
import star.format;
import star.output_proxy;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.weighted_pool;
import star.logging;
import star.io_device;
import star.json_builder;
import star.set;
import star.color;
import star.ref_ptr;
import star.listener;
import star.lua;
import star.audio;
import star.map;
import star.periodic_function;
import star.periodic;
import star.ordered_set;
import star.image;

import star.lua_root;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.collision_block;
import star.assets;
import star.asset_graph;
import star.engine_kernel;
import star.execution;
import star.task;
import star.root_base;
import star.root;
import star.configuration;
import star.scripted_entity;
import star.status_effect_entity;
import star.animation;
import star.particle;
import star.lua_components;
import star.effect_emitter;
import star.projectile;
import star.mixer;
import star.entity_rendering_types;
import star.entity_rendering;
import star.animated_part_set;
import star.networked_animator;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.aggressive_entity;
import star.chat_action;
import star.chatty_entity;
import star.lua_animation_component;
import star.lua_actor_movement_component;
import star.actor_entity;
import star.monster_database;
import star.monster;
import star.humanoid;
import star.emote_entity;
import star.lounging_entities;
import star.tool_user_entity;
import star.npc_database;
import star.npc;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.object;
import star.plant;
import star.mobile_entity;
import star.uuid;
import star.inventory_types;
import star.ai_types;
import star.player_types;
import star.player;
import star.item_drop;
import star.dungeon_generator;
import star.worker_pool;
import star.vehicle;
import star.player_factory;
import star.entity_factory;
import star.stored_functions;
import star.treasure;
import star.name_generator;

import star.terrain_database;
import star.liquids_database;
import star.vehicle_database;
import star.tileset_database;
import star.species_database;
import star.projectile_database;
import star.ai_database;
import star.behavior_database;
import star.dance_database;
import star.tech_database;
import star.codex_database;
import star.collection_database;
import star.stagehand_database;
import star.emote_processor;
import star.damage_database;
import star.effect_source_database;
import star.particle_database;
import star.radio_message_database;
import star.status_effect_database;
import star.quest_template_database;
import star.spawn_type_database;
import star.tenant_database;
import star.statistics_database;
import star.versioning_database;
import star.item_database;
import star.material_database;
import star.biome_database;
import star.image_metadata_database;
import star.object_database;
import star.plant_database;

import star.plant_drop;

import star.algorithm;
namespace Star {

namespace {
unsigned const ROOT_MAINTENANCE_SLEEP = 5000;
constexpr unsigned ROOT_LOAD_THREADS = 4;
}  // namespace

Root::Root(Settings settings)
    : random_(0),
      execution_("Root CPU"),
      kernel_(logger_, execution_),
      settings_(std::move(settings)) {}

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

                               cleanup_resource_(objectDatabase_);
                               cleanup_resource_(itemDatabase_);
                               cleanup_resource_(monsterDatabase_);
                               cleanup_resource_(assets_);
                               cleanup_resource_(tenantDatabase_);
                               cleanup_resource_(imageMetadataDatabase_);

                               if (settings_.mixRandomEntropy) {
                                   auto entropy = random_.mix_seed();
                                   if (!entropy)
                                       return std::unexpected(std::move(entropy.error()));
                               }

                               {
                                   std::lock_guard locker(configuration_.mutex);
                                   auto written = write_config_();
                                   if (!written)
                                       return std::unexpected(std::move(written.error()));
                               }

                               maintenanceStopCondition_.wait_for(locker,
                                                                  std::chrono::milliseconds(
                                                                      ROOT_MAINTENANCE_SLEEP));
                           }
                           return {};
                       });
    if (!maintenance)
        return std::unexpected(std::move(maintenance.error()));
    maintenanceThread_ = std::move(*maintenance);

    return logger_.info("Root: Done preparing Root.");
}

Root::~Root() {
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

    {
        std::lock_guard lock(configuration_.mutex);
        if (auto written = write_config_(); !written)
            EmergencyLog::error("Root: Could not write configuration during shutdown: {}",
                                Star::output_exception(written.error(), true));
    }

    modStorage_.reset();
}

std::expected<void, StarException> Root::reload() {
    return reload_resources_({});
}

std::expected<void, StarException> Root::reload_resources_(std::optional<StringList> directories) {
    logger_.reset_exception_repeats();
    auto logged = logger_.info("Root: Reloading from disk");
    if (!logged)
        return std::unexpected(std::move(logged.error()));

    auto retireResources = [this, &directories]<root_resource_type... T>(ResourceSlot<T>&... slots)
        -> std::expected<std::tuple<std::shared_ptr<T>...>, StarException> {
        // Braced initialization takes locks in order. Factories may hold a slot
        // while calling other getters, so each dependency must appear later.
        auto locks = std::tuple{std::unique_lock(slots.mutex)...};
        auto written = write_config_();
        if (!written)
            return std::unexpected(std::move(written.error()));

        if (directories)
            modDirectories_ = std::move(*directories);
        assetsGeneration_.fetch_add(1, std::memory_order_relaxed);
        danceDatabaseGeneration_.fetch_add(1, std::memory_order_relaxed);
        savedConfigRevision_.reset();
        return std::tuple{std::move(slots.value)...};
    };

    {
        // Keep the lock order and retirement list together. The returned owners
        // are released without slot locks, before notifying listeners.
        auto retired =
            retireResources(entityFactory_, speciesDatabase_, itemDatabase_, objectDatabase_,
                            playerFactory_, npcDatabase_, stagehandDatabase_, vehicleDatabase_,
                            monsterDatabase_, plantDatabase_, projectileDatabase_, biomeDatabase_,
                            dungeonDefinitions_, tilesetDatabase_, statisticsDatabase_,
                            liquidsDatabase_, materialDatabase_, damageDatabase_,
                            effectSourceDatabase_, statusEffectDatabase_, treasureDatabase_,
                            codexDatabase_, behaviorDatabase_, techDatabase_, aiDatabase_,
                            questTemplateDatabase_, emoteProcessor_, terrainDatabase_,
                            particleDatabase_, versioningDatabase_, functionDatabase_,
                            imageMetadataDatabase_, tenantDatabase_, nameGenerator_, danceDatabase_,
                            spawnTypeDatabase_, radioMessageDatabase_, collectionDatabase_,
                            configuration_, assets_);
        if (!retired)
            return std::unexpected(std::move(retired.error()));
    }

    return reloadListeners_.trigger();
}

std::expected<void, StarException> Root::load_mods(StringList directories, bool reloadNow) {
    if (reloadNow)
        return reload_resources_(std::move(directories));
    std::lock_guard lock(assets_.mutex);
    modDirectories_ = std::move(directories);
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

std::expected<void, StarException> Root::Loading::finish() {
    // Only the owner joins. The last branch may still be unwinding its receiver.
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
    std::vector<Task<void>> loaders;
    loaders.reserve(40);
    auto add = [&root, &scope, &loaders]<root_resource_type T>(
                   std::expected<std::shared_ptr<T>, StarException> (Root::*method)()) {
        loaders.emplace_back(
            schedule<void>(scope,
                           [&root, method](std::stop_token) -> std::expected<void, StarException> {
                               auto loaded = (root.*method)();
                               if (!loaded)
                                   return std::unexpected(std::move(loaded.error()));
                               return {};
                           }));
    };
    add(&Root::assets);
    add(&Root::configuration);
    add(&Root::codex_database);
    add(&Root::behavior_database);
    add(&Root::tech_database);
    add(&Root::ai_database);
    add(&Root::quest_template_database);
    add(&Root::emote_processor);
    add(&Root::terrain_database);
    add(&Root::particle_database);
    add(&Root::versioning_database);
    add(&Root::function_database);
    add(&Root::image_metadata_database);
    add(&Root::tenant_database);
    add(&Root::name_generator);
    add(&Root::dance_database);
    add(&Root::spawn_type_database);
    add(&Root::radio_message_database);
    add(&Root::collection_database);
    add(&Root::statistics_database);
    add(&Root::species_database);
    add(&Root::projectile_database);
    add(&Root::stagehand_database);
    add(&Root::damage_database);
    add(&Root::effect_source_database);
    add(&Root::status_effect_database);
    add(&Root::treasure_database);
    add(&Root::material_database);
    add(&Root::object_database);
    add(&Root::npc_database);
    add(&Root::plant_database);
    add(&Root::item_database);
    add(&Root::monster_database);
    add(&Root::vehicle_database);
    add(&Root::player_factory);
    add(&Root::entity_factory);
    add(&Root::biome_database);
    add(&Root::liquids_database);
    add(&Root::dungeon_definitions);
    add(&Root::tileset_database);

    auto loaded = co_await when_all(std::move(loaders));
    if (!loaded)
        co_return std::unexpected(std::move(loaded.error()));
    auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt);
    auto logged = root.logger_.info("Root: Loaded everything in {} seconds", elapsed.count());
    if (!logged)
        co_return std::unexpected(std::move(logged.error()));

    if (auto loadedAssets = root.assets_.snapshot())
        loadedAssets->clear_cache();
    co_return TaskResult<void>{};
}

ListenerSubscription Root::subscribe_reload(std::weak_ptr<Listener> reloadListener) {
    return reloadListeners_.subscribe(std::move(reloadListener));
}

std::expected<void, StarException> Root::hot_reload() {
    auto loaded = assets();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    (*loaded)->hot_reload();
    return reloadListeners_.trigger();
}

String Root::to_storage_path(String const& path) const {
    return File::relative_to(settings_.storageDirectory, File::convert_dir_separators(path));
}

std::expected<std::shared_ptr<Assets const>, StarException> Root::assets() {
    std::unique_lock lock(assets_.mutex);
    while (!assets_.value) {
        auto generation = assets_generation();
        lock.unlock();
        auto allowed = configuration().and_then([](std::shared_ptr<Configuration> const& config) {
            return config->get_path("safe.allowRemoteAssets", true).and_then([](Json const& value) {
                return value.to_bool();
            });
        });
        lock.lock();
        if (assets_.value || generation != assets_generation())
            continue;
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        return load_resource_locked_(assets_, "Assets",
                                     [this, allowRemote = *allowed]()
                                         -> std::expected<std::shared_ptr<Assets>, StarException> {
                                         auto directories = settings_.assetDirectories;
                                         directories.append_range(modDirectories_);
                                         auto settings = settings_.assetsSettings;
                                         settings.allowRemoteAssets =
                                             settings.allowRemoteAssets && allowRemote;
                                         auto loaded =
                                             Assets::create_discovered(logger_, random_, logMap_,
                                                                       std::move(settings),
                                                                       directories,
                                                                       settings_.assetSources);
                                         if (!loaded)
                                             return std::unexpected(std::move(loaded.error()));
                                         auto logged =
                                             logger_.info("Assets digest is {}",
                                                          hex_encode((*loaded)->digest()));
                                         if (!logged)
                                             return std::unexpected(std::move(logged.error()));
                                         return loaded;
                                     });
    }
    return assets_.value;
}

std::expected<AssetGraph, StarException> Root::asset_graph() {
    auto loaded = assets();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return AssetGraph::create(assets_generation(), std::move(*loaded));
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
        if (modStorageUsedIds_.contains(id.utf8())) {
            auto base = Star::format("{} ({})", name, File::base_name(path));
            id = base;
            if (modStorageUsedIds_.contains(id.utf8()) || naturalNames.contains(id.utf8())) {
                auto digest = hex_encode(sha256(path));
                id = Star::format("{} [{}]", base, digest);
                for (std::size_t suffix = 1;
                     modStorageUsedIds_.contains(id.utf8()) || naturalNames.contains(id.utf8());
                     ++suffix)
                    id = Star::format("{} [{}:{}]", base, digest, suffix);
            }
        }
        auto entry = modStorageIds_.emplace(path.utf8(), std::move(id)).first;
        modStorageUsedIds_.insert(entry->second.utf8());
    }
    return std::cref(modStorageIds_.at(sourcePath.utf8()));
}

std::expected<std::shared_ptr<Configuration>, StarException> Root::configuration() {
    return load_resource_(configuration_, "Configuration",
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
                                          auto contents =
                                              File::read_file_string(*runtimeConfigFile_);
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
                                              settings_.defaultConfiguration
                                                  .get("configurationVersion", {});
                                          if (!defaultVersion)
                                              return std::unexpected(
                                                  std::move(defaultVersion.error()));
                                          if (*version != *defaultVersion)
                                              return std::unexpected(ConfigurationException(
                                                  "User config version does not match default "
                                                  "config version"));
                                          auto config = parsed->to_object();
                                          if (!config)
                                              return std::unexpected(std::move(config.error()));
                                          auto defaults =
                                              settings_.defaultConfiguration.object_ptr();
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
                                              logger_
                                                  .warn_exception(Star::
                                                                      format("Root: Failed to load "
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
    return load_resource_(objectDatabase_, "ObjectDatabase");
}

std::expected<std::shared_ptr<PlantDatabase const>, StarException> Root::plant_database() {
    return load_resource_(plantDatabase_, "PlantDatabase");
}

std::expected<std::shared_ptr<ProjectileDatabase const>, StarException>
Root::projectile_database() {
    return load_resource_(projectileDatabase_, "ProjectileDatabase");
}

std::expected<std::shared_ptr<MonsterDatabase const>, StarException> Root::monster_database() {
    return load_resource_(monsterDatabase_, "MonsterDatabase");
}

std::expected<std::shared_ptr<NpcDatabase const>, StarException> Root::npc_database() {
    return load_resource_(npcDatabase_, "NpcDatabase");
}

std::expected<std::shared_ptr<StagehandDatabase const>, StarException> Root::stagehand_database() {
    return load_resource_(stagehandDatabase_, "StagehandDatabase");
}

std::expected<std::shared_ptr<VehicleDatabase const>, StarException> Root::vehicle_database() {
    return load_resource_(vehicleDatabase_, "VehicleDatabase");
}

std::expected<std::shared_ptr<PlayerFactory const>, StarException> Root::player_factory() {
    return load_resource_(playerFactory_, "PlayerFactory");
}

std::expected<std::shared_ptr<EntityFactory const>, StarException> Root::entity_factory() {
    return load_resource_(entityFactory_, "EntityFactory");
}

std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException> Root::name_generator() {
    return load_resource_(nameGenerator_, "NameGenerator");
}

std::expected<std::shared_ptr<ItemDatabase const>, StarException> Root::item_database() {
    return load_resource_(itemDatabase_, "ItemDatabase");
}

std::expected<std::shared_ptr<MaterialDatabase const>, StarException> Root::material_database() {
    return load_resource_(materialDatabase_, "MaterialDatabase",
                          [this]()
                              -> std::expected<std::shared_ptr<MaterialDatabase>, StarException> {
                              auto assetDatabase = assets();
                              if (!assetDatabase)
                                  return std::unexpected(std::move(assetDatabase.error()));
                              auto particles = particle_database();
                              if (!particles)
                                  return std::unexpected(std::move(particles.error()));
                              auto metadata = image_metadata_database();
                              if (!metadata)
                                  return std::unexpected(std::move(metadata.error()));
                              return MaterialDatabase::create(**assetDatabase, **particles,
                                                              **metadata, logger(), random());
                          });
}

std::expected<std::shared_ptr<TerrainDatabase const>, StarException> Root::terrain_database() {
    return load_resource_(terrainDatabase_, "TerrainDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return TerrainDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<BiomeDatabase const>, StarException> Root::biome_database() {
    return load_resource_(biomeDatabase_, "BiomeDatabase");
}

std::expected<std::shared_ptr<LiquidsDatabase const>, StarException> Root::liquids_database() {
    return load_resource_(liquidsDatabase_, "LiquidsDatabase",
                          [this]()
                              -> std::expected<std::shared_ptr<LiquidsDatabase>, StarException> {
                              auto assetDatabase = assets();
                              if (!assetDatabase)
                                  return std::unexpected(std::move(assetDatabase.error()));
                              auto materials = material_database();
                              if (!materials)
                                  return std::unexpected(std::move(materials.error()));
                              return LiquidsDatabase::create(**assetDatabase, **materials);
                          });
}

std::expected<std::shared_ptr<StatusEffectDatabase const>, StarException>
Root::status_effect_database() {
    return load_resource_(statusEffectDatabase_, "StatusEffectDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return StatusEffectDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<DamageDatabase const>, StarException> Root::damage_database() {
    return load_resource_(damageDatabase_, "DamageDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return DamageDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<ParticleDatabase const>, StarException> Root::particle_database() {
    return load_resource_(particleDatabase_, "ParticleDatabase");
}

std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException>
Root::effect_source_database() {
    return load_resource_(effectSourceDatabase_, "EffectSourceDatabase");
}

std::expected<std::shared_ptr<FunctionDatabase const>, StarException> Root::function_database() {
    return load_resource_(functionDatabase_, "FunctionDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return FunctionDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<TreasureDatabase const>, StarException> Root::treasure_database() {
    return load_resource_(treasureDatabase_, "TreasureDatabase");
}

std::expected<std::shared_ptr<DungeonDefinitions const>, StarException>
Root::dungeon_definitions() {
    return load_resource_(dungeonDefinitions_, "DungeonDefinitions");
}

std::expected<std::shared_ptr<TilesetDatabase const>, StarException> Root::tileset_database() {
    return load_resource_(tilesetDatabase_, "TilesetDatabase");
}

std::expected<std::shared_ptr<StatisticsDatabase const>, StarException>
Root::statistics_database() {
    return load_resource_(statisticsDatabase_, "StatisticsDatabase");
}

std::expected<std::shared_ptr<EmoteProcessor const>, StarException> Root::emote_processor() {
    return load_resource_(emoteProcessor_, "EmoteProcessor", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return EmoteProcessor::create(*source);
        });
    });
}

std::expected<std::shared_ptr<SpeciesDatabase const>, StarException> Root::species_database() {
    return load_resource_(speciesDatabase_, "SpeciesDatabase");
}

std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException>
Root::image_metadata_database() {
    return load_resource_(imageMetadataDatabase_, "ImageMetadataDatabase",
                          [this]() -> std::expected<std::shared_ptr<ImageMetadataDatabase>,
                                                    StarException> {
                              return std::make_shared<ImageMetadataDatabase>(*this);
                          });
}

std::expected<std::shared_ptr<VersioningDatabase const>, StarException>
Root::versioning_database() {
    return load_resource_(versioningDatabase_, "VersioningDatabase");
}

std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
Root::quest_template_database() {
    return load_resource_(questTemplateDatabase_, "QuestTemplateDatabase", [this] {
        return assets().and_then([this](std::shared_ptr<Assets const> const& assets) {
            return QuestTemplateDatabase::create(*assets, logger());
        });
    });
}

std::expected<std::shared_ptr<AiDatabase const>, StarException> Root::ai_database() {
    return load_resource_(aiDatabase_, "AiDatabase");
}

std::expected<std::shared_ptr<TechDatabase const>, StarException> Root::tech_database() {
    return load_resource_(techDatabase_, "TechDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& assets) {
            return TechDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<CodexDatabase const>, StarException> Root::codex_database() {
    return load_resource_(codexDatabase_, "CodexDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& assets) {
            return CodexDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<BehaviorDatabase const>, StarException> Root::behavior_database() {
    return load_resource_(behaviorDatabase_, "BehaviorDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> assets) {
            return BehaviorDatabase::create(std::move(assets));
        });
    });
}

std::expected<std::shared_ptr<TenantDatabase const>, StarException> Root::tenant_database() {
    return load_resource_(tenantDatabase_, "TenantDatabase");
}

std::expected<std::shared_ptr<DanceDatabase const>, StarException> Root::dance_database() {
    return load_resource_(danceDatabase_, "DanceDatabase", [this] {
        return assets().and_then([this](std::shared_ptr<Assets const> const& source) {
            return DanceDatabase::create(*source, logger());
        });
    });
}

std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException> Root::spawn_type_database() {
    return load_resource_(spawnTypeDatabase_, "SpawnTypeDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return SpawnTypeDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
Root::radio_message_database() {
    return load_resource_(radioMessageDatabase_, "RadioMessageDatabase");
}

std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
Root::collection_database() {
    return load_resource_(collectionDatabase_, "CollectionDatabase");
}

Root::Settings& Root::settings() {
    return settings_;
}

std::expected<void, StarException> Root::write_config_() {
    if (!runtimeConfigFile_ || !configuration_.value)
        return {};
    auto snapshot = configuration_.value->snapshot();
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

template <root_resource_type T>
requires requires(Root& root) {
    { T::create(root) } -> std::same_as<std::expected<std::shared_ptr<T>, StarException>>;
}
std::expected<std::shared_ptr<T>, StarException> Root::load_resource_(ResourceSlot<T>& slot,
                                                                      std::string_view name) {
    return load_resource_(slot, name, [this] { return T::create(*this); });
}

template <root_resource_type T, root_resource_factory_for<T> Factory>
std::expected<std::shared_ptr<T>, StarException>
Root::load_resource_(ResourceSlot<T>& slot, std::string_view name, Factory&& factory) {
    std::lock_guard lock(slot.mutex);
    return load_resource_locked_(slot, name, std::forward<Factory>(factory));
}

template <root_resource_type T, root_resource_factory_for<T> Factory>
std::expected<std::shared_ptr<T>, StarException>
Root::load_resource_locked_(ResourceSlot<T>& slot, std::string_view name, Factory&& factory) {
    if (!slot.value) {
        auto const startedAt = std::chrono::steady_clock::now();
        auto loaded = std::forward<Factory>(factory)();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt);
        auto logged = logger_.info("Root: Loaded {} in {} seconds", name, elapsed.count());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        slot.value = std::move(*loaded);
    }
    return slot.value;
}

template <root_resource_cleanup T>
void Root::cleanup_resource_(ResourceSlot<T>& slot) {
    if (auto snapshot = slot.snapshot())
        snapshot->cleanup();
}

}  // namespace Star
