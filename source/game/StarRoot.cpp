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
import star.version;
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
import star.asset_source;
import star.directory_asset_source;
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
import star.packed_asset_source;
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
  unsigned const RootMaintenanceSleep = 5000;
  unsigned const RootLoadThreads = 4;
}

Root::Root(Settings settings)
  : m_random(0), m_workers("Root CPU"), m_settings(std::move(settings)) {}

std::expected<std::unique_ptr<Root>, StarException> Root::create(Settings settings) {
  auto root = std::unique_ptr<Root>(new Root(std::move(settings)));
  auto initialized = root->initialize();
  if (!initialized)
    return std::unexpected(std::move(initialized.error()));
  return root;
}

std::expected<void, StarException> Root::initialize() {
  auto identity = Curve25519::KeySet::create();
  if (!identity)
    return std::unexpected(std::move(identity.error()));
  m_identity.emplace(std::move(*identity));
  auto random = m_random.seed();
  if (!random)
    return std::unexpected(std::move(random.error()));
  if (m_settings.runtimeConfigFile)
    m_runtimeConfigFile = toStoragePath(*m_settings.runtimeConfigFile);

  auto storageExists = File::is_directory(m_settings.storageDirectory);
  if (!storageExists)
    return std::unexpected(std::move(storageExists.error()));
  if (!*storageExists) {
    auto made = File::create_directory(m_settings.storageDirectory);
    if (!made)
      return std::unexpected(std::move(made.error()));
  }

  if (m_settings.logFile) {
    String logFile =
      File::relative_to(m_settings.logDirectory.value_or(m_settings.storageDirectory), *m_settings.logFile);
    String oldLogDirectory = m_settings.logDirectory.value_or(File::relative_to(m_settings.storageDirectory, "logs"));
    auto logDirectoryExists = File::is_directory(oldLogDirectory);
    if (!logDirectoryExists)
      return std::unexpected(std::move(logDirectoryExists.error()));
    if (!*logDirectoryExists) {
      auto made = File::create_directory(oldLogDirectory);
      if (!made)
        return std::unexpected(std::move(made.error()));
    }

    auto backupFile = File::relative_to(oldLogDirectory, *m_settings.logFile);
    auto backup = File::backup_file_in_sequence(logFile, backupFile, m_settings.logFileBackups);
    if (!backup)
      return std::unexpected(std::move(backup.error()));
    auto sink = FileLogSink::create(logFile, m_settings.logLevel, true, m_settings.logFileSizeLimit,
                                    m_settings.logFileBackups, std::move(backupFile));
    if (!sink)
      return std::unexpected(std::move(sink.error()));
    m_logger.add_sink(std::move(*sink));
  }
  m_logger.stdout_sink()->set_level(m_settings.logLevel);

  if (m_settings.quiet)
    m_logger.remove_stdout_sink();

  auto preparing = m_logger.info("Root: Preparing...");
  if (!preparing)
    return std::unexpected(std::move(preparing.error()));

  m_maintenanceStopSource = std::stop_source{};
  auto maintenance = Thread::invoke("Root::maintenanceMain", [this, stopToken = m_maintenanceStopSource.get_token()]() -> std::expected<void, StarException> {
      std::unique_lock locker(m_maintenanceStopMutex);
      while (!stopToken.stop_requested()) {
        m_reload_listeners.prune();

        {
          std::unique_lock locker(m_objectDatabaseMutex);
          if (std::shared_ptr<ObjectDatabase> objectDb = m_objectDatabase) {
            locker.unlock();
            objectDb->cleanup();
          }
        }
        {
          std::unique_lock locker(m_itemDatabaseMutex);
          if (std::shared_ptr<ItemDatabase> itemDb = m_itemDatabase) {
            locker.unlock();
            itemDb->cleanup();
          }
        }
        {
          std::unique_lock locker(m_monster_database_mutex);
          if (std::shared_ptr<MonsterDatabase> monster_db = m_monster_database) {
            locker.unlock();
            monster_db->cleanup();
          }
        }
        {
          std::unique_lock locker(m_assetsMutex);
          if (std::shared_ptr<Assets> assets = m_assets) {
            locker.unlock();
            assets->cleanup();
          }
        }
        {
          std::unique_lock locker(m_tenantDatabaseMutex);
          if (std::shared_ptr<TenantDatabase> tenantDb = m_tenantDatabase) {
            locker.unlock();
            tenantDb->cleanup();
          }
        }
        {
          std::unique_lock locker(m_image_metadata_database_mutex);
          if (std::shared_ptr<ImageMetadataDatabase> metadata = m_image_metadata_database) {
            locker.unlock();
            metadata->cleanup();
          }
        }

        if (m_settings.mix_random_entropy) {
          auto entropy = m_random.mix_seed();
          if (!entropy)
            return std::unexpected(std::move(entropy.error()));
        }

        {
          std::lock_guard locker(m_configurationMutex);
          auto written = write_config();
          if (!written)
            return std::unexpected(std::move(written.error()));
        }

        m_maintenanceStopCondition.wait_for(locker, std::chrono::milliseconds(RootMaintenanceSleep));
      }
      return {};
    });
  if (!maintenance)
    return std::unexpected(std::move(maintenance.error()));
  m_maintenanceThread = std::move(*maintenance);

  return m_logger.info("Root: Done preparing Root.");
}

Root::~Root() {
  if (auto logged = m_logger.info("Root: Shutting down Root"); !logged)
    EmergencyLog::error("Root: Shutdown log failed: {}", Star::output_exception(logged.error(), true));

  {
    std::lock_guard locker(m_maintenanceStopMutex);
    m_maintenanceStopSource.request_stop();
    m_maintenanceStopCondition.notify_one();
  }
  if (m_maintenanceThread) {
    if (auto finished = m_maintenanceThread.finish(); !finished)
      EmergencyLog::error("Root: Maintenance failed during shutdown: {}", Star::output_exception(finished.error(), true));
  }
  if (auto finished = m_workers.finish(); !finished)
    EmergencyLog::error("Root: Worker shutdown failed: {}", Star::output_exception(finished.error(), true));

  m_reload_listeners.clear();

  if (auto written = write_config(); !written)
    EmergencyLog::error("Root: Could not write configuration during shutdown: {}", Star::output_exception(written.error(), true));

  m_mod_storage.reset();

}

std::expected<void, StarException> Root::reload() {
  m_logger.reset_exception_repeats();
  auto logged = m_logger.info("Root: Reloading from disk");
  if (!logged)
    return std::unexpected(std::move(logged.error()));

  {
    // We need to lock all the mutexes to reset everything to cause it to be
    // reloaded, but whenever we lock individual members we should always do it
    // in the same order (well, the same order*ing* not necessarily the same
    // order) to avoid deadlocks.  This means that we need to enumerate the
    // finicky, implicit dependency order that we have due to each member's
    // constructor referencing root recursively.

    // Entity factory depends on all the entity databases and the versioning
    // database.
    std::lock_guard entityFactoryLock(m_entityFactoryMutex);

    // Species database depends on the item database.
    std::lock_guard speciesDatabaseLock(m_speciesDatabaseMutex);

    // Item database depends on object database and codex database
    std::lock_guard itemDatabaseLock(m_itemDatabaseMutex);

    // These databases depend on various things below, but not the item database
    std::lock_guard objectDatabaseLock(m_objectDatabaseMutex);
    std::lock_guard player_factory_lock(m_player_factory_mutex);
    std::lock_guard npc_database_lock(m_npc_database_mutex);
    std::lock_guard stagehandDatabaseLock(m_stagehandDatabaseMutex);
    std::lock_guard vehicleDatabaseLock(m_vehicleDatabaseMutex);
    std::lock_guard monster_database_lock(m_monster_database_mutex);
    std::lock_guard plant_database_lock(m_plant_database_mutex);
    std::lock_guard projectile_database_lock(m_projectile_database_mutex);

    // Biome database depends on liquids, materials, and stored function
    // databases.
    std::lock_guard biome_database_lock(m_biome_database_mutex);

    // Dungeon definitions database depends on the material and liquids database
    std::lock_guard dungeonDefinitionsLock(m_dungeonDefinitionsMutex);
    std::lock_guard tilesetDatabaseLock(m_tilesetDatabaseMutex);

    std::lock_guard statisticsDatabaseLock(m_statisticsDatabaseMutex);

    // Liquids database depends on the materials database
    std::lock_guard liquids_database_lock(m_liquids_database_mutex);

    // Material database depends on particle and image metadata databases.
    std::lock_guard material_database_lock(m_material_database_mutex);

    // Databases that depend on functions database.
    std::lock_guard damageDatabaseLock(m_damageDatabaseMutex);
    std::lock_guard effectSourceDatabaseLock(m_effectSourceDatabaseMutex);
    std::lock_guard statusEffectDatabaseLock(m_statusEffectDatabaseMutex);
    std::lock_guard treasureDatabaseLock(m_treasureDatabaseMutex);

    // Databases that don't depend on anything other than assets
    std::lock_guard codex_database_lock(m_codex_database_mutex);
    std::lock_guard behavior_database_lock(m_behavior_database_mutex);
    std::lock_guard tech_database_lock(m_tech_database_mutex);
    std::lock_guard ai_database_lock(m_ai_database_mutex);
    std::lock_guard quest_template_database_lock(m_quest_template_database_mutex);
    std::lock_guard emoteProcessorLock(m_emoteProcessorMutex);
    std::lock_guard terrainDatabaseLock(m_terrainDatabaseMutex);
    std::lock_guard particle_database_lock(m_particle_database_mutex);
    std::lock_guard versioningDatabaseLock(m_versioningDatabaseMutex);
    std::lock_guard functionDatabaseLock(m_functionDatabaseMutex);
    std::lock_guard image_metadata_database_lock(m_image_metadata_database_mutex);
    std::lock_guard tenantDatabaseLock(m_tenantDatabaseMutex);
    std::lock_guard name_generator_lock(m_name_generator_mutex);
    std::lock_guard dance_database_lock(m_dance_database_mutex);
    std::lock_guard spawnTypeDatabaseLock(m_spawnTypeDatabaseMutex);
    std::lock_guard radio_message_database_lock(m_radio_message_database_mutex);
    std::lock_guard collection_database_lock(m_collection_database_mutex);

    // Configuration and Assets are at the very bottom of the hierarchy.
    std::lock_guard configurationLock(m_configurationMutex);
    std::lock_guard assetsLock(m_assetsMutex);

    auto written = write_config();
    if (!written)
      return std::unexpected(std::move(written.error()));

    m_entityFactory.reset();
    m_speciesDatabase.reset();
    m_itemDatabase.reset();
    m_objectDatabase.reset();
    m_player_factory.reset();
    m_stagehandDatabase.reset();
    m_vehicleDatabase.reset();
    m_npc_database.reset();
    m_monster_database.reset();
    m_plant_database.reset();
    m_projectile_database.reset();
    m_biome_database.reset();
    m_dungeonDefinitions.reset();
    m_tilesetDatabase.reset();
    m_statisticsDatabase.reset();
    m_liquids_database.reset();
    m_material_database.reset();
    m_damageDatabase.reset();
    m_effectSourceDatabase.reset();
    m_statusEffectDatabase.reset();
    m_treasureDatabase.reset();
    m_codex_database.reset();
    m_behavior_database.reset();
    m_tech_database.reset();
    m_ai_database.reset();
    m_quest_template_database.reset();
    m_emoteProcessor.reset();
    m_terrainDatabase.reset();
    m_particle_database.reset();
    m_versioningDatabase.reset();
    m_functionDatabase.reset();
    m_image_metadata_database.reset();
    m_tenantDatabase.reset();
    m_name_generator.reset();
    m_dance_database.reset();
    m_dance_database_generation.fetch_add(1, std::memory_order_relaxed);
    m_spawnTypeDatabase.reset();
    m_radio_message_database.reset();
    m_collection_database.reset();
    m_assets.reset();
    m_configuration.reset();
    m_saved_config_revision.reset();
  }

  return m_reload_listeners.trigger();
}

std::expected<void, StarException> Root::loadMods(StringList modDirectories, bool _reload) {
  // Need to clear mod directories because there was an update for UGC, which have been added already as it assumes an update isn't needed.  
  if (_reload)
    m_modDirectories.clear();

  std::lock_guard locker(m_modsMutex);
  m_modDirectories = std::move(modDirectories);
  
  if (_reload)
    return reload();
  return {};
}

std::expected<void, StarException> Root::fullyLoad() {
  WorkerPool workerPool("Root::fullyLoad");
  auto started = workerPool.start(RootLoadThreads);
  if (!started)
    return std::unexpected(std::move(started.error()));
  List<WorkerPoolHandle> loaders;

  loaders.reserve(40);

  auto add = [&](auto method) {
    loaders.push_back(workerPool.add_work([this, method]() -> std::expected<void, StarException> {
      auto loaded = (this->*method)();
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
  add(&Root::emoteProcessor);
  add(&Root::terrainDatabase);
  add(&Root::particle_database);
  add(&Root::versioningDatabase);
  add(&Root::functionDatabase);
  add(&Root::image_metadata_database);
  add(&Root::tenantDatabase);
  add(&Root::name_generator);
  add(&Root::dance_database);
  add(&Root::spawnTypeDatabase);
  add(&Root::radio_message_database);
  add(&Root::collection_database);
  add(&Root::statisticsDatabase);
  add(&Root::speciesDatabase);
  add(&Root::projectile_database);
  add(&Root::stagehandDatabase);
  add(&Root::damageDatabase);
  add(&Root::effectSourceDatabase);
  add(&Root::statusEffectDatabase);
  add(&Root::treasureDatabase);
  add(&Root::material_database);
  add(&Root::object_database);
  add(&Root::npc_database);
  add(&Root::plant_database);
  add(&Root::itemDatabase);
  add(&Root::monster_database);
  add(&Root::vehicleDatabase);
  add(&Root::player_factory);
  add(&Root::entityFactory);
  add(&Root::biome_database);
  add(&Root::liquids_database);
  add(&Root::dungeonDefinitions);
  add(&Root::tilesetDatabase);

  auto startSeconds = std::chrono::time_point_cast<std::chrono::duration<double>>(std::chrono::steady_clock::now());
  std::optional<StarException> failure;
  for (auto& loader : loaders) {
    auto finished = loader.finish();
    if (!finished && !failure)
      failure = std::move(finished.error());
  }
  // Every accepted job borrows this Root. Drain the entire pool even on failure.
  auto finished = workerPool.finish();
  if (!finished && !failure)
    failure = std::move(finished.error());
  if (failure)
    return std::unexpected(std::move(*failure));
  auto logged = m_logger.info("Root: Loaded everything in {} seconds", (std::chrono::time_point_cast<std::chrono::duration<double>>(std::chrono::steady_clock::now()) - startSeconds).count());
  if (!logged)
    return std::unexpected(std::move(logged.error()));

  {
    std::lock_guard locker(m_assetsMutex);
    if (m_assets)
      m_assets->clear_cache();
  }
  return {};
}

ListenerSubscription Root::subscribe_reload(std::weak_ptr<Listener> reload_listener) {
  return m_reload_listeners.subscribe(std::move(reload_listener));
}

std::expected<void, StarException> Root::hotReload() {
  auto loaded = assets();
  if (!loaded)
    return std::unexpected(std::move(loaded.error()));
  (*loaded)->hot_reload();
  return m_reload_listeners.trigger();
}

String Root::toStoragePath(String const& path) const {
  return File::relative_to(m_settings.storageDirectory, File::convert_dir_separators(path));
}

std::expected<std::shared_ptr<Assets const>, StarException> Root::assets() {
  {
    std::lock_guard locker(m_assetsMutex);
    if (m_assets)
      return m_assets;
  }
  // Read configuration without holding the assets lock: reload takes these
  // two Root locks in configuration -> assets order.
  auto config = configuration();
  if (!config)
    return std::unexpected(std::move(config.error()));
  auto configured = (*config)->get_path("safe.allowRemoteAssets", true);
  if (!configured)
    return std::unexpected(std::move(configured.error()));
  auto allowed = configured->to_bool();
  if (!allowed)
    return std::unexpected(std::move(allowed.error()));
  return loadMemberFunction<Assets>(m_assets, m_assetsMutex, "Assets", [this, allowRemote = *allowed]() -> std::expected<std::shared_ptr<Assets>, StarException> {
      StringList assetDirectories = m_settings.assetDirectories;
      assetDirectories.append_range(m_modDirectories);
      auto assetSources = scanForAssetSources(assetDirectories, m_settings.assetSources);
      if (!assetSources)
        return std::unexpected(std::move(assetSources.error()));
      auto settings = m_settings.assetsSettings;
      settings.allow_remote_assets = settings.allow_remote_assets && allowRemote;
      auto loaded = Assets::create(m_logger, m_random, m_logMap, std::move(settings), std::move(*assetSources));
      if (!loaded)
        return std::unexpected(std::move(loaded.error()));
      auto logged = m_logger.info("Assets digest is {}", hex_encode((*loaded)->digest()));
      if (!logged)
        return std::unexpected(std::move(logged.error()));
      return loaded;
    });
}

std::expected<std::reference_wrapper<ModStorage>, StarException> Root::mod_storage() & {
  std::lock_guard lock(m_mod_storage_mutex);
  if (!m_mod_storage) {
    auto storage = ModStorage::create(m_logger, toStoragePath("modstorage"));
    if (!storage)
      return std::unexpected(std::move(storage.error()));
    m_mod_storage = std::move(*storage);
  }
  return std::ref(*m_mod_storage);
}

std::expected<std::reference_wrapper<String const>, StarException> Root::mod_storage_id(
    Assets const& assets, String const& source_path) & {
  std::lock_guard lock(m_mod_storage_mutex);
  if (auto id = m_mod_storage_ids.find(source_path.utf8()); id != m_mod_storage_ids.end())
    return std::cref(id->second);

  auto paths = assets.asset_sources();
  if (std::ranges::find(paths, source_path) == paths.end())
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
    if (auto value = metadata->find_ref("name"); value && value->get().is_type(Json::Type::String)) {
      auto named = value->get().to_string();
      if (!named)
        return std::unexpected(std::move(named.error()));
      if (!named->empty())
        name = std::move(*named);
    }
    sources.emplace_back(std::move(path), std::move(name));
  }
  std::unordered_set<std::string_view> natural_names;
  natural_names.reserve(sources.size());
  for (auto const& source : sources)
    natural_names.insert(source.second.utf8());

  for (auto const& [path, name] : sources) {
    if (m_mod_storage_ids.contains(path.utf8()))
      continue;
    String id = name;
    if (m_mod_storage_used_ids.contains(id.utf8())) {
      auto base = Star::format("{} ({})", name, File::base_name(path));
      id = base;
      if (m_mod_storage_used_ids.contains(id.utf8()) || natural_names.contains(id.utf8())) {
        auto digest = hex_encode(sha256(path));
        id = Star::format("{} [{}]", base, digest);
        for (std::size_t suffix = 1;
             m_mod_storage_used_ids.contains(id.utf8()) || natural_names.contains(id.utf8()); ++suffix)
          id = Star::format("{} [{}:{}]", base, digest, suffix);
      }
    }
    auto entry = m_mod_storage_ids.emplace(path.utf8(), std::move(id)).first;
    m_mod_storage_used_ids.insert(entry->second.utf8());
  }
  return std::cref(m_mod_storage_ids.at(source_path.utf8()));
}

std::expected<std::shared_ptr<Configuration>, StarException> Root::configuration() {
  return loadMemberFunction<Configuration>(m_configuration, m_configurationMutex, "Configuration",
    [this]() -> std::expected<std::shared_ptr<Configuration>, StarException> {
      Json currentConfig = m_settings.defaultConfiguration;
      if (m_runtimeConfigFile) {
        auto exists = File::is_regular_file(*m_runtimeConfigFile);
        if (!exists)
          return std::unexpected(std::move(exists.error()));
        if (!*exists) {
          auto logged = m_logger.info("Root: no runtime config file, creating new default runtime config");
          if (!logged)
            return std::unexpected(std::move(logged.error()));
        } else {
          auto readConfiguration = [this]() -> std::expected<Json, StarException> {
            auto contents = File::read_file_string(*m_runtimeConfigFile);
            if (!contents)
              return std::unexpected(std::move(contents.error()));
            auto parsed = Json::parse_json(*contents);
            if (!parsed)
              return std::unexpected(std::move(parsed.error()));
            if (!parsed->is_type(Json::Type::Object))
              return std::unexpected(ConfigurationException("User config is not of JSON type Object"));
            auto version = parsed->get("configurationVersion", {});
            if (!version)
              return std::unexpected(std::move(version.error()));
            auto defaultVersion = m_settings.defaultConfiguration.get("configurationVersion", {});
            if (!defaultVersion)
              return std::unexpected(std::move(defaultVersion.error()));
            if (*version != *defaultVersion)
              return std::unexpected(ConfigurationException("User config version does not match default config version"));
            auto config = parsed->to_object();
            if (!config)
              return std::unexpected(std::move(config.error()));
            auto defaults = m_settings.defaultConfiguration.object_ptr();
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
            auto logged = m_logger.warn_exception(
              Star::format("Root: Failed to load user configuration file {}, resetting user config",
                           *m_runtimeConfigFile),
              ExceptionDiagnostic(loaded.error()));
            if (!logged)
              return std::unexpected(std::move(logged.error()));
            auto backup = File::rename(*m_runtimeConfigFile, *m_runtimeConfigFile + ".old");
            if (!backup)
              return std::unexpected(std::move(backup.error()));
          }
        }
      }
      return std::make_shared<Configuration>(m_settings.defaultConfiguration, std::move(currentConfig));
    });
}

std::expected<std::shared_ptr<ObjectDatabase const>, StarException> Root::object_database() {
  return loadMember(m_objectDatabase, m_objectDatabaseMutex, "ObjectDatabase", *this);
}

std::expected<std::shared_ptr<PlantDatabase const>, StarException> Root::plant_database() {
  return loadMember(m_plant_database, m_plant_database_mutex, "PlantDatabase", *this);
}

std::expected<std::shared_ptr<ProjectileDatabase const>, StarException> Root::projectile_database() {
  return loadMember(m_projectile_database, m_projectile_database_mutex, "ProjectileDatabase", *this);
}

std::expected<std::shared_ptr<MonsterDatabase const>, StarException> Root::monster_database() {
  return loadMember(m_monster_database, m_monster_database_mutex, "MonsterDatabase", *this);
}

std::expected<std::shared_ptr<NpcDatabase const>, StarException> Root::npc_database() {
  return loadMember(m_npc_database, m_npc_database_mutex, "NpcDatabase", *this);
}

std::expected<std::shared_ptr<StagehandDatabase const>, StarException> Root::stagehandDatabase() {
  return loadMember(m_stagehandDatabase, m_stagehandDatabaseMutex, "StagehandDatabase", *this);
}

std::expected<std::shared_ptr<VehicleDatabase const>, StarException> Root::vehicleDatabase() {
  return loadMember(m_vehicleDatabase, m_vehicleDatabaseMutex, "VehicleDatabase", *this);
}

std::expected<std::shared_ptr<PlayerFactory const>, StarException> Root::player_factory() {
  return loadMember(m_player_factory, m_player_factory_mutex, "PlayerFactory", *this);
}

std::expected<std::shared_ptr<EntityFactory const>, StarException> Root::entityFactory() {
  return loadMember(m_entityFactory, m_entityFactoryMutex, "EntityFactory", *this);
}

std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException> Root::name_generator() {
  return loadMember(m_name_generator, m_name_generator_mutex, "NameGenerator", *this);
}

std::expected<std::shared_ptr<ItemDatabase const>, StarException> Root::itemDatabase() {
  return loadMember(m_itemDatabase, m_itemDatabaseMutex, "ItemDatabase", *this);
}

std::expected<std::shared_ptr<MaterialDatabase const>, StarException> Root::material_database() {
  return loadMemberFunction<MaterialDatabase>(m_material_database, m_material_database_mutex, "MaterialDatabase",
    [this]() -> std::expected<std::shared_ptr<MaterialDatabase>, StarException> {
      auto asset_database = assets();
      if (!asset_database) return std::unexpected(std::move(asset_database.error()));
      auto particles = particle_database();
      if (!particles) return std::unexpected(std::move(particles.error()));
      auto metadata = image_metadata_database();
      if (!metadata) return std::unexpected(std::move(metadata.error()));
      return MaterialDatabase::create(**asset_database, **particles, **metadata, logger(), random());
    });
}

std::expected<std::shared_ptr<TerrainDatabase const>, StarException> Root::terrainDatabase() {
  return loadMemberFunction<TerrainDatabase>(m_terrainDatabase, m_terrainDatabaseMutex, "TerrainDatabase", [this] {
    return assets().and_then([this](auto const& a) { return TerrainDatabase::create(a, random()); });
  });
}

std::expected<std::shared_ptr<BiomeDatabase const>, StarException> Root::biome_database() {
  return loadMember(m_biome_database, m_biome_database_mutex, "BiomeDatabase", *this);
}

std::expected<std::shared_ptr<LiquidsDatabase const>, StarException> Root::liquids_database() {
  return loadMemberFunction<LiquidsDatabase>(m_liquids_database, m_liquids_database_mutex, "LiquidsDatabase",
    [this]() -> std::expected<std::shared_ptr<LiquidsDatabase>, StarException> {
      auto asset_database = assets();
      if (!asset_database) return std::unexpected(std::move(asset_database.error()));
      auto materials = material_database();
      if (!materials) return std::unexpected(std::move(materials.error()));
      return LiquidsDatabase::create(**asset_database, **materials);
    });
}

std::expected<std::shared_ptr<StatusEffectDatabase const>, StarException> Root::statusEffectDatabase() {
  return loadMemberFunction<StatusEffectDatabase>(m_statusEffectDatabase, m_statusEffectDatabaseMutex, "StatusEffectDatabase", [this] {
    return assets().and_then([](auto const& a) { return StatusEffectDatabase::create(a); });
  });
}

std::expected<std::shared_ptr<DamageDatabase const>, StarException> Root::damageDatabase() {
  return loadMemberFunction<DamageDatabase>(m_damageDatabase, m_damageDatabaseMutex, "DamageDatabase", [this] {
    return assets().and_then([](auto const& a) { return DamageDatabase::create(a); });
  });
}

std::expected<std::shared_ptr<ParticleDatabase const>, StarException> Root::particle_database() {
  return loadMember(m_particle_database, m_particle_database_mutex, "ParticleDatabase", *this);
}

std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException> Root::effectSourceDatabase() {
  return loadMember(m_effectSourceDatabase, m_effectSourceDatabaseMutex, "EffectSourceDatabase", *this);
}

std::expected<std::shared_ptr<FunctionDatabase const>, StarException> Root::functionDatabase() {
  return loadMemberFunction<FunctionDatabase>(m_functionDatabase, m_functionDatabaseMutex, "FunctionDatabase", [this] {
    return assets().and_then([](auto const& a) { return FunctionDatabase::create(a); });
  });
}

std::expected<std::shared_ptr<TreasureDatabase const>, StarException> Root::treasureDatabase() {
  return loadMember(m_treasureDatabase, m_treasureDatabaseMutex, "TreasureDatabase", *this);
}

std::expected<std::shared_ptr<DungeonDefinitions const>, StarException> Root::dungeonDefinitions() {
  return loadMember(m_dungeonDefinitions, m_dungeonDefinitionsMutex, "DungeonDefinitions", *this);
}

std::expected<std::shared_ptr<TilesetDatabase const>, StarException> Root::tilesetDatabase() {
  return loadMember(m_tilesetDatabase, m_tilesetDatabaseMutex, "TilesetDatabase", *this);
}

std::expected<std::shared_ptr<StatisticsDatabase const>, StarException> Root::statisticsDatabase() {
  return loadMember(m_statisticsDatabase, m_statisticsDatabaseMutex, "StatisticsDatabase", *this);
}

std::expected<std::shared_ptr<EmoteProcessor const>, StarException> Root::emoteProcessor() {
  return loadMemberFunction<EmoteProcessor>(m_emoteProcessor, m_emoteProcessorMutex, "EmoteProcessor", [this] {
    return assets().and_then([](auto const& a) { return EmoteProcessor::create(a); });
  });
}

std::expected<std::shared_ptr<SpeciesDatabase const>, StarException> Root::speciesDatabase() {
  return loadMember(m_speciesDatabase, m_speciesDatabaseMutex, "SpeciesDatabase", *this);
}

std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException> Root::image_metadata_database() {
  return loadMemberFunction<ImageMetadataDatabase>(m_image_metadata_database, m_image_metadata_database_mutex, "ImageMetadataDatabase",
    [this]() -> std::expected<std::shared_ptr<ImageMetadataDatabase>, StarException> {
      return std::make_shared<ImageMetadataDatabase>(*this);
    });
}

std::expected<std::shared_ptr<VersioningDatabase const>, StarException> Root::versioningDatabase() {
  return loadMember(m_versioningDatabase, m_versioningDatabaseMutex, "VersioningDatabase", *this);
}

std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException> Root::quest_template_database() {
  return loadMemberFunction<QuestTemplateDatabase>(m_quest_template_database, m_quest_template_database_mutex, "QuestTemplateDatabase", [this] {
    return assets().and_then([this](std::shared_ptr<Assets const> const& assets) {
      return QuestTemplateDatabase::create(*assets, logger());
    });
  });
}

std::expected<std::shared_ptr<AiDatabase const>, StarException> Root::ai_database() {
  return loadMember(m_ai_database, m_ai_database_mutex, "AiDatabase", *this);
}

std::expected<std::shared_ptr<TechDatabase const>, StarException> Root::tech_database() {
  return loadMemberFunction<TechDatabase>(m_tech_database, m_tech_database_mutex, "TechDatabase", [this] {
    return assets().and_then([](std::shared_ptr<Assets const> const& assets) { return TechDatabase::create(*assets); });
  });
}

std::expected<std::shared_ptr<CodexDatabase const>, StarException> Root::codex_database() {
  return loadMemberFunction<CodexDatabase>(m_codex_database, m_codex_database_mutex, "CodexDatabase", [this] {
    return assets().and_then([](std::shared_ptr<Assets const> const& assets) { return CodexDatabase::create(*assets); });
  });
}

std::expected<std::shared_ptr<BehaviorDatabase const>, StarException> Root::behavior_database() {
  return loadMemberFunction<BehaviorDatabase>(m_behavior_database, m_behavior_database_mutex, "BehaviorDatabase", [this] {
    return assets().and_then([](std::shared_ptr<Assets const> assets) { return BehaviorDatabase::create(std::move(assets)); });
  });
}

std::expected<std::shared_ptr<TenantDatabase const>, StarException> Root::tenantDatabase() {
  return loadMember(m_tenantDatabase, m_tenantDatabaseMutex, "TenantDatabase", *this);
}

std::expected<std::shared_ptr<DanceDatabase const>, StarException> Root::dance_database() {
  return loadMemberFunction<DanceDatabase>(m_dance_database, m_dance_database_mutex, "DanceDatabase", [this] {
    return assets().and_then([this](std::shared_ptr<Assets const> const& source) {
      return DanceDatabase::create(*source, logger());
    });
  });
}

std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException> Root::spawnTypeDatabase() {
  return loadMemberFunction<SpawnTypeDatabase>(m_spawnTypeDatabase, m_spawnTypeDatabaseMutex, "SpawnTypeDatabase", [this] {
    return assets().and_then([](auto const& a) { return SpawnTypeDatabase::create(a); });
  });
}

std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException> Root::radio_message_database() {
  return loadMember(m_radio_message_database, m_radio_message_database_mutex, "RadioMessageDatabase", *this);
}

std::expected<std::shared_ptr<CollectionDatabase const>, StarException> Root::collection_database() {
  return loadMember(m_collection_database, m_collection_database_mutex, "CollectionDatabase", *this);
}

Root::Settings& Root::settings() {
  return m_settings;
}

std::expected<StringList, StarException> Root::scanForAssetSources(StringList const& directories, StringList const& manual) {
  struct AssetSource {
    String path;
    std::optional<String> name;
    std::optional<String> version;
    float priority;
    StringList requires_;
    StringList includes;
  };
  List<std::shared_ptr<AssetSource>> assetSources;
  StringMap<std::shared_ptr<AssetSource>> namedSources;

  auto processEntry = [&](String const& sourcePath, bool isDirectory) -> std::expected<bool, StarException> {
    std::shared_ptr<Star::AssetSource> source;
    auto name = File::base_name(sourcePath);
    auto hidden = name.starts_with(".");
    if (!hidden) return std::unexpected(std::move(hidden.error()));
    if (!*hidden) {
      hidden = name.starts_with("_");
      if (!hidden) return std::unexpected(std::move(hidden.error()));
    }
    if (*hidden) {
      auto logged = m_logger.info("Root: Skipping hidden '{}' in asset directory", name);
      if (!logged) return std::unexpected(std::move(logged.error()));
    } else if (isDirectory) {
      auto created = DirectoryAssetSource::create(m_logger, sourcePath);
      if (!created) return std::unexpected(std::move(created.error()));
      source = std::move(*created);
    } else {
      auto packed = sourcePath.ends_with(".pak");
      if (!packed) return std::unexpected(std::move(packed.error()));
      if (*packed) {
        auto created = PackedAssetSource::create(sourcePath);
        if (!created) return std::unexpected(std::move(created.error()));
        source = std::move(*created);
      } else {
        auto logged = m_logger.warn("Root: Unrecognized file in asset directory '{}', skipping", name);
        if (!logged) return std::unexpected(std::move(logged.error()));
      }
    }

    if (!source)
      return false;

    auto const& metadata = source->metadata();

    auto assetSource = std::make_shared<AssetSource>();
    assetSource->path = sourcePath;
    if (auto value = metadata.maybe("name")) {
      auto parsed = value->to_string();
      if (!parsed) return std::unexpected(std::move(parsed.error()));
      assetSource->name = std::move(*parsed);
    }
    if (auto value = metadata.maybe("version")) {
      auto printed = value->print_string();
      if (!printed) return std::unexpected(std::move(printed.error()));
      assetSource->version = std::move(*printed);
    }
    auto priority = metadata.value("priority", 0.0f).to_float();
    if (!priority) return std::unexpected(std::move(priority.error()));
    assetSource->priority = *priority;
    auto required = json_to_string_list(metadata.value("requires", JsonArray{}));
    if (!required) return std::unexpected(std::move(required.error()));
    assetSource->requires_ = std::move(*required);
    auto included = json_to_string_list(metadata.value("includes", JsonArray{}));
    if (!included) return std::unexpected(std::move(included.error()));
    assetSource->includes = std::move(*included);

    if (assetSource->name.value_or(String{}) == "asterbound_base" && assetSource->version.value_or(String{}) != bundled_assets_version) {
      return std::unexpected(AssetSourceException(Star::format("\n\nAsterbound bundled assets version mismatch!\nAsterbound v{} requires asterbound_base v{}, but the loaded assets are v{}\n",
        product_version, bundled_assets_version, assetSource->version.value_or(String{})), false));
    }

    if (assetSource->name) {
      if (auto oldAssetSource = namedSources.value(*assetSource->name)) {
        if (oldAssetSource->priority <= assetSource->priority) {
          auto logged = m_logger.warn("Root: Overriding duplicate asset source '{}' named '{}' with higher or equal priority source '{}",
              oldAssetSource->path, *assetSource->name, assetSource->path);
          if (!logged) return std::unexpected(std::move(logged.error()));
          *oldAssetSource = *assetSource;
        } else {
          auto logged = m_logger.warn("Root: Skipping duplicate asset source '{}' named '{}', previous source '{}' has higher priority",
              assetSource->path, *assetSource->name, oldAssetSource->priority);
          if (!logged) return std::unexpected(std::move(logged.error()));
        }
      } else {
        namedSources[*assetSource->name] = assetSource;
        assetSources.push_back(std::move(assetSource));
      }
    } else {
      assetSources.push_back(std::move(assetSource));
    }

    return true;
  };

  // Scan for assets in each given directory, the first-level ordering of asset
  // sources comes from the scanning order here, and then alphabetically by the
  // file / directory name

  for (auto const& directory : directories) {
    auto directoryExists = File::is_directory(directory);
    if (!directoryExists) return std::unexpected(std::move(directoryExists.error()));
    if (!*directoryExists) {
      auto logged = m_logger.info("Root: Skipping asset directory '{}', directory not found", directory);
      if (!logged) return std::unexpected(std::move(logged.error()));
      continue;
    }

    auto logged = m_logger.info("Root: Scanning for asset sources in directory '{}'", directory);
    if (!logged) return std::unexpected(std::move(logged.error()));
    auto entries = File::directory_entries(directory, true);
    if (!entries) return std::unexpected(std::move(entries.error()));
    entries->sort();
    for (auto& entry : *entries) {
      auto processed = processEntry(File::relative_to(directory, entry.first), entry.second);
      if (!processed) return std::unexpected(std::move(processed.error()));
    }
  }

  // Take in any manual asset source paths

  for (auto& path : manual) {
    auto directory = File::is_directory(path);
    if (!directory) return std::unexpected(std::move(directory.error()));
    auto processed = processEntry(path, *directory);
    if (!processed) return std::unexpected(std::move(processed.error()));
  }

  // Then, order asset sources so that lower priority assets come before higher
  // priority ones

  assetSources.sort([](auto const& a, auto const& b) {
      return 
        a->priority == b->priority ? 
          a->name.value_or(a->path) < b->name.value_or(b->path) : 
          a->priority < b->priority;
    });

  // Finally, sort asset sources so that sources that have dependencies come
  // after their dependencies.

  HashSet<std::shared_ptr<AssetSource>> workingSet;
  OrderedHashSet<std::shared_ptr<AssetSource>> dependencySortedSources;

  std::function<std::expected<void, StarException>(std::shared_ptr<AssetSource>)> dependencySortVisit;
  dependencySortVisit = [&](std::shared_ptr<AssetSource> source) -> std::expected<void, StarException> {
    if (workingSet.contains(source))
      return std::unexpected(AssetSourceException("Asset dependencies form a cycle"));

    if (dependencySortedSources.contains(source))
      return {};

    workingSet.add(source);

    for (auto const& includeName : source->includes) {
      if (auto include = namedSources.find_ref(includeName)) {
        auto visited = dependencySortVisit(include->get());
        if (!visited) return std::unexpected(std::move(visited.error()));
      }
    }

    for (auto const& requirementName : source->requires_) {
      if (auto requirement = namedSources.find_ref(requirementName)) {
        auto visited = dependencySortVisit(requirement->get());
        if (!visited) return std::unexpected(std::move(visited.error()));
      } else {
        return std::unexpected(AssetSourceException(Star::format("Asset source '{}' is missing dependency '{}'{}", source->name ? *source->name : "<unnamed>", requirementName,
          requirementName != "base" ? "" :
            "\n\nThe base Starbound asset package could not be found, please copy it from another Starbound install!\n"
            "(Locate 'packed.pak' in vanilla Starbound's assets folder, then copy it to Asterbound's assets folder.)\n"), false));
      }
    }

    workingSet.remove(source);

    dependencySortedSources.add(std::move(source));
    return {};
  };

  for (auto source : assetSources) {
    auto visited = dependencySortVisit(std::move(source));
    if (!visited) return std::unexpected(std::move(visited.error()));
  }

  StringList sourcePaths;
  for (auto const& source : dependencySortedSources) {
    auto path = File::convert_dir_separators(source->path);
    auto logged = source->name
      ? m_logger.info("Root: Detected asset source named '{}'{} at '{}'", *source->name, source->version ? Star::format(" version '{}'", *source->version) : "", path)
      : m_logger.info("Root: Detected unnamed asset source at '{}'", path);
    if (!logged) return std::unexpected(std::move(logged.error()));
    sourcePaths.push_back(path);
  }

  return sourcePaths;
}

std::expected<void, StarException> Root::write_config() {
  if (!m_configuration)
    return {};
  auto snapshot = m_configuration->snapshot();
  if (m_saved_config_revision == snapshot.revision)
    return {};
  if (m_last_runtime_config != snapshot.value) {
    if (m_runtimeConfigFile) {
      auto logged = m_logger.info("Root: Writing runtime configuration to '{}'", *m_runtimeConfigFile);
      if (!logged) return std::unexpected(std::move(logged.error()));
      auto contents = snapshot.value.print_json(2, true);
      if (!contents) return std::unexpected(std::move(contents.error()));
      auto written = File::overwrite_file_with_rename(*contents, *m_runtimeConfigFile);
      if (!written) return std::unexpected(std::move(written.error()));
    }
    m_last_runtime_config = std::move(snapshot.value);
  }
  m_saved_config_revision = snapshot.revision;
  return {};
}

std::expected<std::reference_wrapper<WorkerPool>, StarException> Root::workers() {
  std::lock_guard locker(m_workersStartMutex);
  if (!m_workersStarted) {
    auto started = m_workers.start(std::max(1u, std::thread::hardware_concurrency()));
    if (!started) return std::unexpected(std::move(started.error()));
    m_workersStarted = true;
  }
  return std::ref(m_workers);
}

std::expected<std::reference_wrapper<bool>, StarException> Root::humanoidHeadRotation() {
  std::lock_guard locker(m_headRotationMutex);
  if (!m_headRotationInitialized) {
    auto config = configuration();
    if (!config) return std::unexpected(std::move(config.error()));
    auto setting = (*config)->get("humanoidHeadRotation");
    if (!setting) return std::unexpected(std::move(setting.error()));
    auto value = setting->opt_bool();
    if (!value) return std::unexpected(std::move(value.error()));
    m_humanoidHeadRotation = value->value_or(true);
    m_headRotationInitialized = true;
  }
  return std::ref(m_humanoidHeadRotation);
}

template <typename T, typename... Params>
[[nodiscard]] std::expected<std::shared_ptr<T>, StarException> Root::loadMember(std::shared_ptr<T>& ptr, std::mutex& mutex, std::string_view name, Params&&... params) {
  return loadMemberFunction<T>(ptr, mutex, name, [&]() {
      return T::create(std::forward<Params>(params)...);
    });
}

template <typename T>
[[nodiscard]] std::expected<std::shared_ptr<T>, StarException> Root::loadMemberFunction(std::shared_ptr<T>& ptr, std::mutex& mutex, std::string_view name, std::function<std::expected<std::shared_ptr<T>, StarException>()> loadFunction) {
  std::lock_guard locker(mutex);
  if (!ptr) {
    auto startSeconds = std::chrono::time_point_cast<std::chrono::duration<double>>(std::chrono::steady_clock::now());
    auto loaded = loadFunction();
    if (!loaded) return std::unexpected(std::move(loaded.error()));
    ptr = std::move(*loaded);
    auto logged = m_logger.info("Root: Loaded {} in {} seconds", name, (std::chrono::time_point_cast<std::chrono::duration<double>>(std::chrono::steady_clock::now()) - startSeconds).count());
    if (!logged) return std::unexpected(std::move(logged.error()));
  }
  return ptr;
}

}
