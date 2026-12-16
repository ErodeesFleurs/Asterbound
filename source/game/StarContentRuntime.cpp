import std;
import star.content_runtime;
import star.root;
import star.assets;
import star.asset_graph;
import star.configuration;
import star.json;
import star.format;
import star.string;
import star.list;
import star.logging;
import star.encode;
import star.random;
import star.monster_database;
import star.npc_database;
import star.dungeon_generator;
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

namespace Star {

struct ContentRuntime::Catalogs {
    // Single registry for storage and retirement. A factory can acquire slots
    // to its right, never the reverse. Configuration and Assets follow these.
    std::tuple<
        ResourceSlot<EntityFactory>, ResourceSlot<SpeciesDatabase>, ResourceSlot<ItemDatabase>,
        ResourceSlot<ObjectDatabase>, ResourceSlot<PlayerFactory>, ResourceSlot<NpcDatabase>,
        ResourceSlot<StagehandDatabase>, ResourceSlot<VehicleDatabase>,
        ResourceSlot<MonsterDatabase>, ResourceSlot<PlantDatabase>,
        ResourceSlot<ProjectileDatabase>, ResourceSlot<BiomeDatabase>,
        ResourceSlot<DungeonDefinitions>, ResourceSlot<TilesetDatabase>,
        ResourceSlot<StatisticsDatabase>, ResourceSlot<LiquidsDatabase>,
        ResourceSlot<MaterialDatabase>, ResourceSlot<DamageDatabase>,
        ResourceSlot<EffectSourceDatabase>, ResourceSlot<StatusEffectDatabase>,
        ResourceSlot<TreasureDatabase>, ResourceSlot<CodexDatabase>, ResourceSlot<BehaviorDatabase>,
        ResourceSlot<TechDatabase>, ResourceSlot<AiDatabase>, ResourceSlot<QuestTemplateDatabase>,
        ResourceSlot<EmoteProcessor>, ResourceSlot<TerrainDatabase>, ResourceSlot<ParticleDatabase>,
        ResourceSlot<VersioningDatabase>, ResourceSlot<FunctionDatabase>,
        ResourceSlot<ImageMetadataDatabase>, ResourceSlot<TenantDatabase>,
        ResourceSlot<PatternedNameGenerator>, ResourceSlot<DanceDatabase>,
        ResourceSlot<SpawnTypeDatabase>, ResourceSlot<RadioMessageDatabase>,
        ResourceSlot<CollectionDatabase>>
        slots;
    template <typename T>
    ResourceSlot<T>& slot() {
        return std::get<ResourceSlot<T>>(slots);
    }
};

ContentRuntime::ContentRuntime(Root& root)
    : root_(root),
      logger_(root.logger()),
      catalogs_(std::make_unique<Catalogs>()) {}

ContentRuntime::~ContentRuntime() = default;

void ContentRuntime::cleanup_() {
    auto clean = [](auto& slot) {
        if (auto value = slot.snapshot())
            value->cleanup();
    };
    clean(catalogs_->slot<ObjectDatabase>());
    clean(catalogs_->slot<ItemDatabase>());
    clean(catalogs_->slot<MonsterDatabase>());
    clean(assets_);
    clean(catalogs_->slot<TenantDatabase>());
    clean(catalogs_->slot<ImageMetadataDatabase>());
}

void ContentRuntime::clear_asset_cache_() {
    if (auto assets = assets_.snapshot())
        assets->clear_cache();
}

void ContentRuntime::stage_(StringList directories) {
    std::lock_guard lock(assets_.mutex);
    modDirectories_ = std::move(directories);
}

std::expected<void, StarException> ContentRuntime::replace_(std::optional<StringList> directories) {
    auto retire = [&]<typename... T>(ResourceSlot<T>&... slots)
        -> std::expected<std::tuple<std::shared_ptr<T>...>, StarException> {
        auto locks = std::tuple{std::unique_lock(slots.mutex)...};
        if (auto written = root_.write_config_(); !written)
            return std::unexpected(std::move(written.error()));
        if (directories)
            modDirectories_ = std::move(*directories);
        root_.savedConfigRevision_.reset();
        auto previous = std::tuple{std::move(slots.value)...};
        publication_.fetch_add(1, std::memory_order_release);
        return previous;
    };
    // Release retired owners outside the locks, before Root notifies listeners.
    auto retired =
        std::apply([&](auto&... slots) { return retire(slots..., root_.configuration_, assets_); },
                   catalogs_->slots);
    if (!retired)
        return std::unexpected(std::move(retired.error()));
    return {};
}

std::expected<std::shared_ptr<Assets const>, StarException>
ContentRuntime::read_(std::type_identity<Assets>) {
    std::unique_lock lock(assets_.mutex);
    while (!assets_.value) {
        auto generation = publication();
        lock.unlock();
        auto allowed =
            root_.configuration().and_then([](std::shared_ptr<Configuration> const& config) {
                return config->get_path("safe.allowRemoteAssets", true)
                    .and_then([](Json const& value) { return value.to_bool(); });
            });
        lock.lock();
        if (assets_.value || generation != publication())
            continue;
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        return assets_.load_locked(logger_, "Assets",
                                   [this, allowRemote = *allowed]()
                                       -> std::expected<std::shared_ptr<Assets>, StarException> {
                                       auto directories = root_.settings_.assetDirectories;
                                       directories.append_range(modDirectories_);
                                       auto settings = root_.settings_.assetsSettings;
                                       settings.allowRemoteAssets =
                                           settings.allowRemoteAssets && allowRemote;
                                       auto loaded =
                                           Assets::create_discovered(logger_, root_.random(),
                                                                     root_.log_map(),
                                                                     std::move(settings),
                                                                     directories,
                                                                     root_.settings_.assetSources);
                                       if (!loaded)
                                           return std::unexpected(std::move(loaded.error()));
                                       auto logged = logger_.info("Assets digest is {}",
                                                                  hex_encode((*loaded)->digest()));
                                       if (!logged)
                                           return std::unexpected(std::move(logged.error()));
                                       return loaded;
                                   });
    }
    return assets_.value;
}

std::expected<AssetGraph, StarException> ContentRuntime::asset_graph() {
    for (;;) {
        auto id = publication();
        auto loaded = get<Assets>();
        if (id != publication())
            continue;
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        return AssetGraph::create(id, std::move(*loaded));
    }
}

std::expected<std::shared_ptr<ObjectDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ObjectDatabase>) {
    return load_resource_(catalogs_->slot<ObjectDatabase>(), "ObjectDatabase");
}

std::expected<std::shared_ptr<PlantDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<PlantDatabase>) {
    return load_resource_(catalogs_->slot<PlantDatabase>(), "PlantDatabase");
}

std::expected<std::shared_ptr<ProjectileDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ProjectileDatabase>) {
    return load_resource_(catalogs_->slot<ProjectileDatabase>(), "ProjectileDatabase");
}

std::expected<std::shared_ptr<MonsterDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<MonsterDatabase>) {
    return load_resource_(catalogs_->slot<MonsterDatabase>(), "MonsterDatabase");
}

std::expected<std::shared_ptr<NpcDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<NpcDatabase>) {
    return load_resource_(catalogs_->slot<NpcDatabase>(), "NpcDatabase");
}

std::expected<std::shared_ptr<StagehandDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<StagehandDatabase>) {
    return load_resource_(catalogs_->slot<StagehandDatabase>(), "StagehandDatabase");
}

std::expected<std::shared_ptr<VehicleDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<VehicleDatabase>) {
    return load_resource_(catalogs_->slot<VehicleDatabase>(), "VehicleDatabase");
}

std::expected<std::shared_ptr<PlayerFactory const>, StarException>
ContentRuntime::read_(std::type_identity<PlayerFactory>) {
    return load_resource_(catalogs_->slot<PlayerFactory>(), "PlayerFactory");
}

std::expected<std::shared_ptr<EntityFactory const>, StarException>
ContentRuntime::read_(std::type_identity<EntityFactory>) {
    return load_resource_(catalogs_->slot<EntityFactory>(), "EntityFactory");
}

std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException>
ContentRuntime::read_(std::type_identity<PatternedNameGenerator>) {
    return load_resource_(catalogs_->slot<PatternedNameGenerator>(), "NameGenerator");
}

std::expected<std::shared_ptr<ItemDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ItemDatabase>) {
    return load_resource_(catalogs_->slot<ItemDatabase>(), "ItemDatabase");
}

std::expected<std::shared_ptr<MaterialDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<MaterialDatabase>) {
    return load_resource_(catalogs_->slot<MaterialDatabase>(), "MaterialDatabase",
                          [this]()
                              -> std::expected<std::shared_ptr<MaterialDatabase>, StarException> {
                              auto assetDatabase = get<Assets>();
                              if (!assetDatabase)
                                  return std::unexpected(std::move(assetDatabase.error()));
                              auto particles = get<ParticleDatabase>();
                              if (!particles)
                                  return std::unexpected(std::move(particles.error()));
                              auto metadata = get<ImageMetadataDatabase>();
                              if (!metadata)
                                  return std::unexpected(std::move(metadata.error()));
                              return MaterialDatabase::create(**assetDatabase, **particles,
                                                              **metadata, logger_, root_.random());
                          });
}

std::expected<std::shared_ptr<TerrainDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TerrainDatabase>) {
    return load_resource_(catalogs_->slot<TerrainDatabase>(), "TerrainDatabase", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return TerrainDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<BiomeDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<BiomeDatabase>) {
    return load_resource_(catalogs_->slot<BiomeDatabase>(), "BiomeDatabase");
}

std::expected<std::shared_ptr<LiquidsDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<LiquidsDatabase>) {
    return load_resource_(catalogs_->slot<LiquidsDatabase>(), "LiquidsDatabase",
                          [this]()
                              -> std::expected<std::shared_ptr<LiquidsDatabase>, StarException> {
                              auto assetDatabase = get<Assets>();
                              if (!assetDatabase)
                                  return std::unexpected(std::move(assetDatabase.error()));
                              auto materials = get<MaterialDatabase>();
                              if (!materials)
                                  return std::unexpected(std::move(materials.error()));
                              return LiquidsDatabase::create(**assetDatabase, **materials);
                          });
}

std::expected<std::shared_ptr<StatusEffectDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<StatusEffectDatabase>) {
    return load_resource_(catalogs_->slot<StatusEffectDatabase>(), "StatusEffectDatabase", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return StatusEffectDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<DamageDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<DamageDatabase>) {
    return load_resource_(catalogs_->slot<DamageDatabase>(), "DamageDatabase", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return DamageDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<ParticleDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ParticleDatabase>) {
    return load_resource_(catalogs_->slot<ParticleDatabase>(), "ParticleDatabase");
}

std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<EffectSourceDatabase>) {
    return load_resource_(catalogs_->slot<EffectSourceDatabase>(), "EffectSourceDatabase");
}

std::expected<std::shared_ptr<FunctionDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<FunctionDatabase>) {
    return load_resource_(catalogs_->slot<FunctionDatabase>(), "FunctionDatabase", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return FunctionDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<TreasureDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TreasureDatabase>) {
    return load_resource_(catalogs_->slot<TreasureDatabase>(), "TreasureDatabase");
}

std::expected<std::shared_ptr<DungeonDefinitions const>, StarException>
ContentRuntime::read_(std::type_identity<DungeonDefinitions>) {
    return load_resource_(catalogs_->slot<DungeonDefinitions>(), "DungeonDefinitions");
}

std::expected<std::shared_ptr<TilesetDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TilesetDatabase>) {
    return load_resource_(catalogs_->slot<TilesetDatabase>(), "TilesetDatabase");
}

std::expected<std::shared_ptr<StatisticsDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<StatisticsDatabase>) {
    return load_resource_(catalogs_->slot<StatisticsDatabase>(), "StatisticsDatabase");
}

std::expected<std::shared_ptr<EmoteProcessor const>, StarException>
ContentRuntime::read_(std::type_identity<EmoteProcessor>) {
    return load_resource_(catalogs_->slot<EmoteProcessor>(), "EmoteProcessor", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return EmoteProcessor::create(*source);
        });
    });
}

std::expected<std::shared_ptr<SpeciesDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<SpeciesDatabase>) {
    return load_resource_(catalogs_->slot<SpeciesDatabase>(), "SpeciesDatabase");
}

std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ImageMetadataDatabase>) {
    return load_resource_(catalogs_->slot<ImageMetadataDatabase>(), "ImageMetadataDatabase",
                          [this]() -> std::expected<std::shared_ptr<ImageMetadataDatabase>,
                                                    StarException> {
                              return std::make_shared<ImageMetadataDatabase>(root_);
                          });
}

std::expected<std::shared_ptr<VersioningDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<VersioningDatabase>) {
    return load_resource_(catalogs_->slot<VersioningDatabase>(), "VersioningDatabase");
}

std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<QuestTemplateDatabase>) {
    return load_resource_(catalogs_->slot<QuestTemplateDatabase>(), "QuestTemplateDatabase",
                          [this] {
                              return get<Assets>().and_then(
                                  [this](std::shared_ptr<Assets const> const& assets) {
                                      return QuestTemplateDatabase::create(*assets, logger_);
                                  });
                          });
}

std::expected<std::shared_ptr<AiDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<AiDatabase>) {
    return load_resource_(catalogs_->slot<AiDatabase>(), "AiDatabase");
}

std::expected<std::shared_ptr<TechDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TechDatabase>) {
    return load_resource_(catalogs_->slot<TechDatabase>(), "TechDatabase", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& assets) {
            return TechDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<CodexDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<CodexDatabase>) {
    return load_resource_(catalogs_->slot<CodexDatabase>(), "CodexDatabase", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& assets) {
            return CodexDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<BehaviorDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<BehaviorDatabase>) {
    return load_resource_(catalogs_->slot<BehaviorDatabase>(), "BehaviorDatabase", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> assets) {
            return BehaviorDatabase::create(std::move(assets));
        });
    });
}

std::expected<std::shared_ptr<TenantDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TenantDatabase>) {
    return load_resource_(catalogs_->slot<TenantDatabase>(), "TenantDatabase");
}

std::expected<std::shared_ptr<DanceDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<DanceDatabase>) {
    return load_resource_(catalogs_->slot<DanceDatabase>(), "DanceDatabase", [this] {
        return get<Assets>().and_then([this](std::shared_ptr<Assets const> const& source) {
            return DanceDatabase::create(*source, logger_);
        });
    });
}

std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<SpawnTypeDatabase>) {
    return load_resource_(catalogs_->slot<SpawnTypeDatabase>(), "SpawnTypeDatabase", [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return SpawnTypeDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<RadioMessageDatabase>) {
    return load_resource_(catalogs_->slot<RadioMessageDatabase>(), "RadioMessageDatabase");
}

std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<CollectionDatabase>) {
    return load_resource_(catalogs_->slot<CollectionDatabase>(), "CollectionDatabase");
}

}  // namespace Star
