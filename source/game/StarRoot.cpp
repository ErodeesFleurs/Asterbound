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
unsigned const RootMaintenanceSleep = 5000;
constexpr unsigned root_load_threads = 4;
}  // namespace

Root::Root(Settings settings)
    : m_random(0),
      m_workers("Root CPU"),
      m_settings(std::move(settings)) {}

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
            File::relative_to(m_settings.logDirectory.value_or(m_settings.storageDirectory),
                              *m_settings.logFile);
        String oldLogDirectory = m_settings.logDirectory.value_or(
            File::relative_to(m_settings.storageDirectory, "logs"));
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
        auto sink =
            FileLogSink::create(logFile, m_settings.logLevel, true, m_settings.logFileSizeLimit,
                                m_settings.logFileBackups, std::move(backupFile));
        if (!sink)
            return std::unexpected(std::move(sink.error()));
        m_logger.add_sink(std::move(*sink));
    }
    m_logger.set_stdout_level(m_settings.logLevel);

    if (m_settings.quiet)
        m_logger.remove_stdout_sink();

    auto preparing = m_logger.info("Root: Preparing...");
    if (!preparing)
        return std::unexpected(std::move(preparing.error()));

    m_maintenanceStopSource = std::stop_source{};
    auto maintenance =
        Thread::invoke("Root::maintenanceMain",
                       [this, stopToken = m_maintenanceStopSource.get_token()]()
                           -> std::expected<void, StarException> {
                           std::unique_lock locker(m_maintenanceStopMutex);
                           while (!stopToken.stop_requested()) {
                               m_reload_listeners.prune();

                               cleanup_resource(m_object_database);
                               cleanup_resource(m_item_database);
                               cleanup_resource(m_monster_database);
                               cleanup_resource(m_assets);
                               cleanup_resource(m_tenant_database);
                               cleanup_resource(m_image_metadata_database);

                               if (m_settings.mix_random_entropy) {
                                   auto entropy = m_random.mix_seed();
                                   if (!entropy)
                                       return std::unexpected(std::move(entropy.error()));
                               }

                               {
                                   std::lock_guard locker(m_configuration.mutex);
                                   auto written = write_config();
                                   if (!written)
                                       return std::unexpected(std::move(written.error()));
                               }

                               m_maintenanceStopCondition.wait_for(locker,
                                                                   std::chrono::milliseconds(
                                                                       RootMaintenanceSleep));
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
        EmergencyLog::error("Root: Shutdown log failed: {}",
                            Star::output_exception(logged.error(), true));

    {
        std::lock_guard locker(m_maintenanceStopMutex);
        m_maintenanceStopSource.request_stop();
        m_maintenanceStopCondition.notify_one();
    }
    if (m_maintenanceThread) {
        if (auto finished = m_maintenanceThread.finish(); !finished)
            EmergencyLog::error("Root: Maintenance failed during shutdown: {}",
                                Star::output_exception(finished.error(), true));
    }
    if (auto finished = m_workers.finish(); !finished)
        EmergencyLog::error("Root: Worker shutdown failed: {}",
                            Star::output_exception(finished.error(), true));

    m_reload_listeners.clear();

    {
        std::lock_guard lock(m_configuration.mutex);
        if (auto written = write_config(); !written)
            EmergencyLog::error("Root: Could not write configuration during shutdown: {}",
                                Star::output_exception(written.error(), true));
    }

    m_mod_storage.reset();
}

std::expected<void, StarException> Root::reload() {
    return reload_resources({});
}

std::expected<void, StarException> Root::reload_resources(std::optional<StringList> directories) {
    m_logger.reset_exception_repeats();
    auto logged = m_logger.info("Root: Reloading from disk");
    if (!logged)
        return std::unexpected(std::move(logged.error()));

    auto retire_resources = [this, &directories]<root_resource_type... T>(ResourceSlot<T>&... slots)
        -> std::expected<std::tuple<std::shared_ptr<T>...>, StarException> {
        // Braced initialization takes locks in order. Factories may hold a slot
        // while calling other getters, so each dependency must appear later.
        auto locks = std::tuple{std::unique_lock(slots.mutex)...};
        auto written = write_config();
        if (!written)
            return std::unexpected(std::move(written.error()));

        if (directories)
            m_mod_directories = std::move(*directories);
        ++m_assets_generation;
        m_dance_database_generation.fetch_add(1, std::memory_order_relaxed);
        m_saved_config_revision.reset();
        return std::tuple{std::move(slots.value)...};
    };

    {
        // Keep the lock order and retirement list together. The returned owners
        // are released without slot locks, before notifying listeners.
        auto retired =
            retire_resources(m_entity_factory, m_species_database, m_item_database,
                             m_object_database, m_player_factory, m_npc_database,
                             m_stagehand_database, m_vehicle_database, m_monster_database,
                             m_plant_database, m_projectile_database, m_biome_database,
                             dungeon_definitions_, tileset_database_, m_statistics_database,
                             m_liquids_database, m_material_database, m_damage_database,
                             m_effect_source_database, m_status_effect_database,
                             m_treasure_database, m_codex_database, m_behavior_database,
                             m_tech_database, m_ai_database, m_quest_template_database,
                             emote_processor_, m_terrain_database, m_particle_database,
                             m_versioning_database, m_function_database, m_image_metadata_database,
                             m_tenant_database, m_name_generator, m_dance_database,
                             m_spawn_type_database, m_radio_message_database, m_collection_database,
                             m_configuration, m_assets);
        if (!retired)
            return std::unexpected(std::move(retired.error()));
    }

    return m_reload_listeners.trigger();
}

std::expected<void, StarException> Root::load_mods(StringList directories, bool reload_now) {
    if (reload_now)
        return reload_resources(std::move(directories));
    std::lock_guard lock(m_assets.mutex);
    m_mod_directories = std::move(directories);
    return {};
}

std::expected<void, StarException> Root::fully_load() {
    auto const started_at = std::chrono::steady_clock::now();
    WorkerPool worker_pool("Root::fully_load");
    auto started = worker_pool.start(root_load_threads);
    if (!started)
        return std::unexpected(std::move(started.error()));

    auto add = [this, &worker_pool]<root_resource_type T>(
                   std::expected<std::shared_ptr<T>, StarException> (Root::*method)()) {
        return worker_pool.add_work([this, method]() -> std::expected<void, StarException> {
            auto loaded = (this->*method)();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            return {};
        });
    };
    auto loaders = std::array{
        add(&Root::assets),
        add(&Root::configuration),
        add(&Root::codex_database),
        add(&Root::behavior_database),
        add(&Root::tech_database),
        add(&Root::ai_database),
        add(&Root::quest_template_database),
        add(&Root::emote_processor),
        add(&Root::terrainDatabase),
        add(&Root::particle_database),
        add(&Root::versioningDatabase),
        add(&Root::function_database),
        add(&Root::image_metadata_database),
        add(&Root::tenantDatabase),
        add(&Root::name_generator),
        add(&Root::dance_database),
        add(&Root::spawn_type_database),
        add(&Root::radio_message_database),
        add(&Root::collection_database),
        add(&Root::statistics_database),
        add(&Root::species_database),
        add(&Root::projectile_database),
        add(&Root::stagehand_database),
        add(&Root::damage_database),
        add(&Root::effect_source_database),
        add(&Root::status_effect_database),
        add(&Root::treasureDatabase),
        add(&Root::material_database),
        add(&Root::object_database),
        add(&Root::npc_database),
        add(&Root::plant_database),
        add(&Root::itemDatabase),
        add(&Root::monster_database),
        add(&Root::vehicleDatabase),
        add(&Root::player_factory),
        add(&Root::entity_factory),
        add(&Root::biome_database),
        add(&Root::liquids_database),
        add(&Root::dungeon_definitions),
        add(&Root::tileset_database),
    };

    std::optional<StarException> failure;
    for (auto const& loader : loaders) {
        auto finished = loader.finish();
        if (!finished && !failure)
            failure.emplace(std::move(finished.error()));
    }
    // Every accepted job borrows this Root. Drain the entire pool even on failure.
    auto finished = worker_pool.finish();
    if (!finished && !failure)
        failure.emplace(std::move(finished.error()));
    if (failure)
        return std::unexpected(std::move(*failure));
    auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started_at);
    auto logged = m_logger.info("Root: Loaded everything in {} seconds", elapsed.count());
    if (!logged)
        return std::unexpected(std::move(logged.error()));

    if (auto loaded_assets = m_assets.snapshot())
        loaded_assets->clear_cache();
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
    std::unique_lock lock(m_assets.mutex);
    while (!m_assets.value) {
        auto generation = m_assets_generation;
        lock.unlock();
        auto allowed = configuration().and_then([](std::shared_ptr<Configuration> const& config) {
            return config->get_path("safe.allowRemoteAssets", true).and_then([](Json const& value) {
                return value.to_bool();
            });
        });
        lock.lock();
        if (m_assets.value || generation != m_assets_generation)
            continue;
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        return load_resource_locked(m_assets, "Assets",
                                    [this, allow_remote = *allowed]()
                                        -> std::expected<std::shared_ptr<Assets>, StarException> {
                                        auto directories = m_settings.assetDirectories;
                                        directories.append_range(m_mod_directories);
                                        auto settings = m_settings.assetsSettings;
                                        settings.allow_remote_assets =
                                            settings.allow_remote_assets && allow_remote;
                                        auto loaded =
                                            Assets::create_discovered(m_logger, m_random, m_logMap,
                                                                      std::move(settings),
                                                                      directories,
                                                                      m_settings.assetSources);
                                        if (!loaded)
                                            return std::unexpected(std::move(loaded.error()));
                                        auto logged =
                                            m_logger.info("Assets digest is {}",
                                                          hex_encode((*loaded)->digest()));
                                        if (!logged)
                                            return std::unexpected(std::move(logged.error()));
                                        return loaded;
                                    });
    }
    return m_assets.value;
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

std::expected<std::reference_wrapper<String const>, StarException>
Root::mod_storage_id(Assets const& assets, String const& source_path) & {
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
                for (std::size_t suffix = 1; m_mod_storage_used_ids.contains(id.utf8()) ||
                                             natural_names.contains(id.utf8());
                     ++suffix)
                    id = Star::format("{} [{}:{}]", base, digest, suffix);
            }
        }
        auto entry = m_mod_storage_ids.emplace(path.utf8(), std::move(id)).first;
        m_mod_storage_used_ids.insert(entry->second.utf8());
    }
    return std::cref(m_mod_storage_ids.at(source_path.utf8()));
}

std::expected<std::shared_ptr<Configuration>, StarException> Root::configuration() {
    return load_resource(m_configuration, "Configuration",
                         [this]() -> std::expected<std::shared_ptr<Configuration>, StarException> {
                             Json currentConfig = m_settings.defaultConfiguration;
                             if (m_runtimeConfigFile) {
                                 auto exists = File::is_regular_file(*m_runtimeConfigFile);
                                 if (!exists)
                                     return std::unexpected(std::move(exists.error()));
                                 if (!*exists) {
                                     auto logged =
                                         m_logger.info("Root: no runtime config file, creating new "
                                                       "default runtime config");
                                     if (!logged)
                                         return std::unexpected(std::move(logged.error()));
                                 } else {
                                     auto readConfiguration =
                                         [this]() -> std::expected<Json, StarException> {
                                         auto contents =
                                             File::read_file_string(*m_runtimeConfigFile);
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
                                         auto defaultVersion = m_settings.defaultConfiguration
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
                                             m_settings.defaultConfiguration.object_ptr();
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
                                             m_logger
                                                 .warn_exception(Star::
                                                                     format("Root: Failed to load "
                                                                            "user configuration "
                                                                            "file {}, resetting "
                                                                            "user config",
                                                                            *m_runtimeConfigFile),
                                                                 ExceptionDiagnostic(
                                                                     loaded.error()));
                                         if (!logged)
                                             return std::unexpected(std::move(logged.error()));
                                         auto backup = File::rename(*m_runtimeConfigFile,
                                                                    *m_runtimeConfigFile + ".old");
                                         if (!backup)
                                             return std::unexpected(std::move(backup.error()));
                                     }
                                 }
                             }
                             return std::make_shared<Configuration>(m_settings.defaultConfiguration,
                                                                    std::move(currentConfig));
                         });
}

std::expected<std::shared_ptr<ObjectDatabase const>, StarException> Root::object_database() {
    return load_resource(m_object_database, "ObjectDatabase");
}

std::expected<std::shared_ptr<PlantDatabase const>, StarException> Root::plant_database() {
    return load_resource(m_plant_database, "PlantDatabase");
}

std::expected<std::shared_ptr<ProjectileDatabase const>, StarException>
Root::projectile_database() {
    return load_resource(m_projectile_database, "ProjectileDatabase");
}

std::expected<std::shared_ptr<MonsterDatabase const>, StarException> Root::monster_database() {
    return load_resource(m_monster_database, "MonsterDatabase");
}

std::expected<std::shared_ptr<NpcDatabase const>, StarException> Root::npc_database() {
    return load_resource(m_npc_database, "NpcDatabase");
}

std::expected<std::shared_ptr<StagehandDatabase const>, StarException> Root::stagehand_database() {
    return load_resource(m_stagehand_database, "StagehandDatabase");
}

std::expected<std::shared_ptr<VehicleDatabase const>, StarException> Root::vehicleDatabase() {
    return load_resource(m_vehicle_database, "VehicleDatabase");
}

std::expected<std::shared_ptr<PlayerFactory const>, StarException> Root::player_factory() {
    return load_resource(m_player_factory, "PlayerFactory");
}

std::expected<std::shared_ptr<EntityFactory const>, StarException> Root::entity_factory() {
    return load_resource(m_entity_factory, "EntityFactory");
}

std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException> Root::name_generator() {
    return load_resource(m_name_generator, "NameGenerator");
}

std::expected<std::shared_ptr<ItemDatabase const>, StarException> Root::itemDatabase() {
    return load_resource(m_item_database, "ItemDatabase");
}

std::expected<std::shared_ptr<MaterialDatabase const>, StarException> Root::material_database() {
    return load_resource(m_material_database, "MaterialDatabase",
                         [this]()
                             -> std::expected<std::shared_ptr<MaterialDatabase>, StarException> {
                             auto asset_database = assets();
                             if (!asset_database)
                                 return std::unexpected(std::move(asset_database.error()));
                             auto particles = particle_database();
                             if (!particles)
                                 return std::unexpected(std::move(particles.error()));
                             auto metadata = image_metadata_database();
                             if (!metadata)
                                 return std::unexpected(std::move(metadata.error()));
                             return MaterialDatabase::create(**asset_database, **particles,
                                                             **metadata, logger(), random());
                         });
}

std::expected<std::shared_ptr<TerrainDatabase const>, StarException> Root::terrainDatabase() {
    return load_resource(m_terrain_database, "TerrainDatabase", [this] {
        return assets().and_then([this](std::shared_ptr<Assets const> const& source) {
            return TerrainDatabase::create(source, random());
        });
    });
}

std::expected<std::shared_ptr<BiomeDatabase const>, StarException> Root::biome_database() {
    return load_resource(m_biome_database, "BiomeDatabase");
}

std::expected<std::shared_ptr<LiquidsDatabase const>, StarException> Root::liquids_database() {
    return load_resource(m_liquids_database, "LiquidsDatabase",
                         [this]()
                             -> std::expected<std::shared_ptr<LiquidsDatabase>, StarException> {
                             auto asset_database = assets();
                             if (!asset_database)
                                 return std::unexpected(std::move(asset_database.error()));
                             auto materials = material_database();
                             if (!materials)
                                 return std::unexpected(std::move(materials.error()));
                             return LiquidsDatabase::create(**asset_database, **materials);
                         });
}

std::expected<std::shared_ptr<StatusEffectDatabase const>, StarException>
Root::status_effect_database() {
    return load_resource(m_status_effect_database, "StatusEffectDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return StatusEffectDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<DamageDatabase const>, StarException> Root::damage_database() {
    return load_resource(m_damage_database, "DamageDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return DamageDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<ParticleDatabase const>, StarException> Root::particle_database() {
    return load_resource(m_particle_database, "ParticleDatabase");
}

std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException>
Root::effect_source_database() {
    return load_resource(m_effect_source_database, "EffectSourceDatabase");
}

std::expected<std::shared_ptr<FunctionDatabase const>, StarException> Root::function_database() {
    return load_resource(m_function_database, "FunctionDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return FunctionDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<TreasureDatabase const>, StarException> Root::treasureDatabase() {
    return load_resource(m_treasure_database, "TreasureDatabase");
}

std::expected<std::shared_ptr<DungeonDefinitions const>, StarException>
Root::dungeon_definitions() {
    return load_resource(dungeon_definitions_, "DungeonDefinitions");
}

std::expected<std::shared_ptr<TilesetDatabase const>, StarException> Root::tileset_database() {
    return load_resource(tileset_database_, "TilesetDatabase");
}

std::expected<std::shared_ptr<StatisticsDatabase const>, StarException>
Root::statistics_database() {
    return load_resource(m_statistics_database, "StatisticsDatabase");
}

std::expected<std::shared_ptr<EmoteProcessor const>, StarException> Root::emote_processor() {
    return load_resource(emote_processor_, "EmoteProcessor", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return EmoteProcessor::create(*source);
        });
    });
}

std::expected<std::shared_ptr<SpeciesDatabase const>, StarException> Root::species_database() {
    return load_resource(m_species_database, "SpeciesDatabase");
}

std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException>
Root::image_metadata_database() {
    return load_resource(m_image_metadata_database, "ImageMetadataDatabase",
                         [this]() -> std::expected<std::shared_ptr<ImageMetadataDatabase>,
                                                   StarException> {
                             return std::make_shared<ImageMetadataDatabase>(*this);
                         });
}

std::expected<std::shared_ptr<VersioningDatabase const>, StarException> Root::versioningDatabase() {
    return load_resource(m_versioning_database, "VersioningDatabase");
}

std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
Root::quest_template_database() {
    return load_resource(m_quest_template_database, "QuestTemplateDatabase", [this] {
        return assets().and_then([this](std::shared_ptr<Assets const> const& assets) {
            return QuestTemplateDatabase::create(*assets, logger());
        });
    });
}

std::expected<std::shared_ptr<AiDatabase const>, StarException> Root::ai_database() {
    return load_resource(m_ai_database, "AiDatabase");
}

std::expected<std::shared_ptr<TechDatabase const>, StarException> Root::tech_database() {
    return load_resource(m_tech_database, "TechDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& assets) {
            return TechDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<CodexDatabase const>, StarException> Root::codex_database() {
    return load_resource(m_codex_database, "CodexDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& assets) {
            return CodexDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<BehaviorDatabase const>, StarException> Root::behavior_database() {
    return load_resource(m_behavior_database, "BehaviorDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> assets) {
            return BehaviorDatabase::create(std::move(assets));
        });
    });
}

std::expected<std::shared_ptr<TenantDatabase const>, StarException> Root::tenantDatabase() {
    return load_resource(m_tenant_database, "TenantDatabase");
}

std::expected<std::shared_ptr<DanceDatabase const>, StarException> Root::dance_database() {
    return load_resource(m_dance_database, "DanceDatabase", [this] {
        return assets().and_then([this](std::shared_ptr<Assets const> const& source) {
            return DanceDatabase::create(*source, logger());
        });
    });
}

std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException> Root::spawn_type_database() {
    return load_resource(m_spawn_type_database, "SpawnTypeDatabase", [this] {
        return assets().and_then([](std::shared_ptr<Assets const> const& source) {
            return SpawnTypeDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
Root::radio_message_database() {
    return load_resource(m_radio_message_database, "RadioMessageDatabase");
}

std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
Root::collection_database() {
    return load_resource(m_collection_database, "CollectionDatabase");
}

Root::Settings& Root::settings() {
    return m_settings;
}

std::expected<void, StarException> Root::write_config() {
    if (!m_configuration.value)
        return {};
    auto snapshot = m_configuration.value->snapshot();
    if (m_saved_config_revision == snapshot.revision)
        return {};
    if (m_last_runtime_config != snapshot.value) {
        if (m_runtimeConfigFile) {
            auto logged =
                m_logger.info("Root: Writing runtime configuration to '{}'", *m_runtimeConfigFile);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            auto contents = snapshot.value.print_json(2, true);
            if (!contents)
                return std::unexpected(std::move(contents.error()));
            auto written = File::overwrite_file_with_rename(*contents, *m_runtimeConfigFile);
            if (!written)
                return std::unexpected(std::move(written.error()));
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
        if (!started)
            return std::unexpected(std::move(started.error()));
        m_workersStarted = true;
    }
    return std::ref(m_workers);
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
std::expected<std::shared_ptr<T>, StarException> Root::load_resource(ResourceSlot<T>& slot,
                                                                     std::string_view name) {
    return load_resource(slot, name, [this] { return T::create(*this); });
}

template <root_resource_type T, root_resource_factory_for<T> Factory>
std::expected<std::shared_ptr<T>, StarException>
Root::load_resource(ResourceSlot<T>& slot, std::string_view name, Factory&& factory) {
    std::lock_guard lock(slot.mutex);
    return load_resource_locked(slot, name, std::forward<Factory>(factory));
}

template <root_resource_type T, root_resource_factory_for<T> Factory>
std::expected<std::shared_ptr<T>, StarException>
Root::load_resource_locked(ResourceSlot<T>& slot, std::string_view name, Factory&& factory) {
    if (!slot.value) {
        auto const started_at = std::chrono::steady_clock::now();
        auto loaded = std::forward<Factory>(factory)();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started_at);
        auto logged = m_logger.info("Root: Loaded {} in {} seconds", name, elapsed.count());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        slot.value = std::move(*loaded);
    }
    return slot.value;
}

template <root_resource_cleanup T>
void Root::cleanup_resource(ResourceSlot<T>& slot) {
    if (auto snapshot = slot.snapshot())
        snapshot->cleanup();
}

}  // namespace Star
