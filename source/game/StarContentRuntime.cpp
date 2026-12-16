import std;
import star.content_runtime;
import star.root;
import star.assets;
import star.asset_graph;
import star.asset_changes;
import star.asset_dependencies;
import star.resource_graph;
import star.set;
import star.map;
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
    using Storage = decltype(RESOURCE_REGISTRY)::Storage<ResourceSlot>;
    Storage slots;
    template <typename T>
    ResourceSlot<T>& slot() {
        return std::get<ResourceSlot<T>>(slots);
    }

    struct Record {
        std::weak_ptr<void const> owner;
        std::uint64_t serial = 0;
        std::size_t producing = 0;
        AssetReads queries;
    };
    std::mutex indexMutex;
    std::uint64_t serial = 0;
    std::array<Record, RESOURCE_COUNT> records;
    std::array<ResourceMask, RESOURCE_COUNT> consumers = RESOURCE_CONSUMERS;
    CaseInsensitiveStringMap<ResourceMask> readers;

    // Requires indexMutex. Transfer paths to the reverse index; retain only
    // scan predicates and source-list reads on the forward side.
    void record(ResourceKey key, AssetReads& reads, ResourceMask dependencies) {
        auto bit = resource_bit(key);
        for (auto const& path : reads.paths) {
            auto normalized = CaseInsensitiveStringView::create(path);
            if (!normalized)
                continue;  // Invalid UTF-8 cannot occur in a published file index.
            if (auto found = readers.find(*normalized); found != readers.end())
                found->second |= bit;
            else
                readers[*CaseInsensitiveString::create(path)] = bit;
        }
        reads.paths.clear();
        records[resource_index(key)].queries.merge(reads);
        for (; dependencies; dependencies &= dependencies - 1)
            consumers[std::countr_zero(dependencies)] |= bit;
    }

    ResourceMask affected(AssetChanges const& changes) const {
        ResourceMask changed = 0;
        for (auto const& key : changes.paths)
            if (auto entry = readers.find(key); entry != readers.end())
                changed |= entry->second;
        for (auto key : RESOURCE_ORDER) {
            auto const& entry = records[resource_index(key)];
            if (!entry.serial || (changed & resource_bit(key)))
                continue;
            // A pending cache fill hasn't committed its read set yet. Retire
            // its owner rather than waiting while holding all catalog locks.
            if (entry.producing || (changes.sources && entry.queries.sources) ||
                std::ranges::any_of(changes.membership, [&](String const& path) {
                    return entry.queries.matches_scan(path);
                }))
                changed |= resource_bit(key);
        }
        return affected_resources(changed, consumers);
    }

    void forget(ResourceMask mask) {
        if (mask == ALL_RESOURCES) {
            readers.clear();
            consumers = RESOURCE_CONSUMERS;
        } else {
            for (auto it = readers.begin(); it != readers.end();) {
                it->second &= ~mask;
                if (it->second)
                    ++it;
                else
                    it = readers.erase(it);
            }
            for (std::size_t i = 0; i < RESOURCE_COUNT; ++i)
                consumers[i] = (consumers[i] & ~mask) | RESOURCE_CONSUMERS[i];
        }
        for (; mask; mask &= mask - 1)
            records[std::countr_zero(mask)] = {};
    }

    // Slot acquisition runs from consumers to dependencies. The indexed
    // array releases retired owners in the same order, outside every lock.
    using Retired = std::array<std::shared_ptr<void const>, RESOURCE_COUNT>;
    auto lock_all(ContentRuntime& runtime) {
        std::array<std::unique_lock<std::mutex>, RESOURCE_COUNT> locks;
        auto defer = [&]<typename T>(ResourceSlot<T>& slot) {
            locks[RESOURCE_PLAN.rank[resource_index(RESOURCE_KEY<T>)]] =
                std::unique_lock(slot.mutex, std::defer_lock);
        };
        std::apply([&](auto&... slot) { (defer(slot), ...); }, slots);
        defer(runtime.assets_);
        defer(runtime.root_.configuration_);
        for (auto& lock : std::views::reverse(locks))
            lock.lock();
        return locks;
    }

    void retire(ContentRuntime& runtime, ResourceMask mask, Retired& retired) {
        auto detach = [&]<typename T>(ResourceSlot<T>& slot) {
            constexpr auto key = RESOURCE_KEY<T>;
            slot.lastFailure.reset();
            if (mask & resource_bit(key))
                retired[RESOURCE_PLAN.rank[resource_index(key)]] = std::move(slot.value);
        };
        std::apply([&](auto&... slot) { (detach(slot), ...); }, slots);
        detach(runtime.assets_);
        detach(runtime.root_.configuration_);
        forget(mask);
    }
};

thread_local std::optional<std::reference_wrapper<ContentRuntime::Observation>>
    ContentRuntime::Observation::current_;

ContentRuntime::Observation::Observation(ContentRuntime& runtime, ResourceKey key)
    : runtime_(runtime),
      key_(key),
      previous_(std::exchange(current_, std::ref(*this))) {}

ContentRuntime::Observation::Observation(
    ContentRuntime& runtime, ResourceKey key,
    std::function<bool(std::shared_ptr<void const> const&)> const& matches)
    : Observation(runtime, key) {
    building_ = false;
    auto& catalogs = *runtime_.catalogs_;
    std::lock_guard lock(catalogs.indexMutex);
    auto& entry = catalogs.records[resource_index(key)];
    if (matches(entry.owner.lock())) {
        serial_ = entry.serial;
        ++entry.producing;
    }
}

ContentRuntime::Observation::~Observation() {
    current_ = previous_;
    if (!serial_)
        return;
    auto& catalogs = *runtime_.catalogs_;
    std::lock_guard lock(catalogs.indexMutex);
    auto& entry = catalogs.records[resource_index(key_)];
    if (entry.serial == serial_) {
        --entry.producing;
        catalogs.record(key_, reads_, dependencies_);
    }
}

void ContentRuntime::publish_(Observation& build, std::shared_ptr<void const> const& owner) {
    std::lock_guard lock(catalogs_->indexMutex);
    auto& entry = catalogs_->records[resource_index(build.key_)];
    entry.owner = owner;
    entry.serial = ++catalogs_->serial;
    catalogs_->record(build.key_, build.reads_, build.dependencies_);
}

std::expected<void, StarException> ContentRuntime::enter_(ResourceKey key) {
    auto current = Observation::current_;
    if (!current)
        return {};
    if (std::addressof(current->get().runtime_) == this)
        current->get().dependencies_ |= resource_bit(key);
    // A lazy read can be nested under another factory. Check the actual
    // outer slot before blocking, not just the innermost cache observer.
    for (; current; current = current->get().previous_) {
        auto const& parent = current->get();
        if (!parent.building_ || std::addressof(parent.runtime_) != this)
            continue;
        auto from = resource_index(parent.key_);
        auto to = resource_index(key);
        if (RESOURCE_PLAN.rank[to] >= RESOURCE_PLAN.rank[from])
            return std::unexpected(
                StarException::format("Resource dependency cycle or lock inversion: {} -> {}",
                                      RESOURCE_DESCRIPTORS[from].name,
                                      RESOURCE_DESCRIPTORS[to].name));
        break;
    }
    return {};
}

std::expected<void, StarException> ContentRuntime::load(ResourceKey key) {
    auto run = [this]<typename T>(ResourceSlot<T>&) {
        if constexpr (std::same_as<T, Configuration>)
            return root_.configuration().transform([](auto const&) {});
        else
            return get<T>().transform([](auto const&) {});
    };
    if (key == ResourceKey::Configuration)
        return run(root_.configuration_);
    if (key == ResourceKey::Assets)
        return run(assets_);
    std::expected<void, StarException> loaded;
    auto visit = [&]<typename T>(ResourceSlot<T>& slot) {
        if (key != RESOURCE_KEY<T>)
            return false;
        loaded = run(slot);
        return true;
    };
    if (!std::apply([&](auto&... slot) { return (visit(slot) || ...); }, catalogs_->slots))
        return std::unexpected(StarException("Unknown resource key"));
    return loaded;
}

ContentRuntime::ContentRuntime(Root& root)
    : root_(root),
      logger_(root.logger()),
      catalogs_(std::make_unique<Catalogs>()) {}

ContentRuntime::~ContentRuntime() {
    // Root has already drained borrowers and saved its configuration.
    Catalogs::Retired retired;
    catalogs_->retire(*this, ALL_RESOURCES, retired);
}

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
    std::lock_guard replace(replacementMutex_);
    std::lock_guard lock(assets_.mutex);
    modDirectories_ = std::move(directories);
}

std::expected<void, StarException> ContentRuntime::replace_(std::optional<StringList> directories) {
    Catalogs::Retired retired;
    std::lock_guard replace(replacementMutex_);
    auto locks = catalogs_->lock_all(*this);
    if (auto written = root_.write_config_(); !written)
        return std::unexpected(std::move(written.error()));
    if (directories)
        modDirectories_ = std::move(*directories);
    root_.savedConfigRevision_.reset();
    std::lock_guard indexLock(catalogs_->indexMutex);
    catalogs_->retire(*this, ALL_RESOURCES, retired);
    publication_.fetch_add(1, std::memory_order_release);
    return {};
}

std::expected<void, StarException> ContentRuntime::reload_changed_(StringList const& paths) {
    Catalogs::Retired retired;
    std::lock_guard replace(replacementMutex_);
    auto previous = assets_.snapshot();
    auto allowed = allow_remote_();
    if (!allowed)
        return std::unexpected(std::move(allowed.error()));
    auto next = discover_(modDirectories_, *allowed);
    if (!next)
        return std::unexpected(std::move(next.error()));
    // Discovery, load scripts and comparison never hold catalog locks.
    auto changes = previous ? AssetChanges::between(*previous, **next, paths)
                            : AssetChanges::between(**next, **next, paths);
    if (!changes)
        return std::unexpected(std::move(changes.error()));

    auto locks = catalogs_->lock_all(*this);
    std::lock_guard indexLock(catalogs_->indexMutex);
    // A prior in-place reload has no trustworthy path delta.
    auto mask = previous && !previous->reload_epoch() && !changes->permissions
                    ? catalogs_->affected(*changes) | resource_bit(ResourceKey::Assets)
                    : ALL_RESOURCES & ~resource_bit(ResourceKey::Configuration);
    catalogs_->retire(*this, mask, retired);
    assets_.value = std::move(*next);
    publication_.fetch_add(1, std::memory_order_release);
    return {};
}

std::expected<bool, StarException> ContentRuntime::allow_remote_() {
    return root_.configuration().and_then([](auto const& config) {
        return config->get_path("safe.allowRemoteAssets", true).and_then([](Json const& value) {
            return value.to_bool();
        });
    });
}

std::expected<std::shared_ptr<Assets>, StarException>
ContentRuntime::discover_(StringList const& mods, bool allowRemote) {
    // A cold lazy catalog may be the first caller of assets(). Discovery's
    // own preloads and load scripts are not reads of that catalog.
    AssetReads discovery;
    std::optional<AssetReadScope> isolated;
    if (AssetReadScope::active())
        isolated.emplace(discovery);
    auto directories = root_.settings_.assetDirectories;
    directories.append_range(mods);
    auto settings = root_.settings_.assetsSettings;
    settings.allowRemoteAssets = settings.allowRemoteAssets && allowRemote;
    auto loaded =
        Assets::create_discovered(logger_, root_.random(), root_.log_map(), std::move(settings),
                                  directories, root_.settings_.assetSources);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto logged = logger_.info("Assets digest is {}", hex_encode((*loaded)->digest()));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return loaded;
}

std::expected<std::shared_ptr<Assets const>, StarException>
ContentRuntime::read_(std::type_identity<Assets>) {
    auto ticket = assets_.failures.load(std::memory_order_acquire);
    std::unique_lock lock(assets_.mutex);
    while (!assets_.value) {
        auto generation = publication();
        lock.unlock();
        auto allowed = allow_remote_();
        lock.lock();
        if (assets_.value || generation != publication())
            continue;
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        return assets_.load_locked(logger_, ticket, [this, allowRemote = *allowed] {
            return discover_(modDirectories_, allowRemote);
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
    return load_resource_(catalogs_->slot<ObjectDatabase>());
}

std::expected<std::shared_ptr<PlantDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<PlantDatabase>) {
    return load_resource_(catalogs_->slot<PlantDatabase>());
}

std::expected<std::shared_ptr<ProjectileDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ProjectileDatabase>) {
    return load_resource_(catalogs_->slot<ProjectileDatabase>());
}

std::expected<std::shared_ptr<MonsterDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<MonsterDatabase>) {
    return load_resource_(catalogs_->slot<MonsterDatabase>());
}

std::expected<std::shared_ptr<NpcDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<NpcDatabase>) {
    return load_resource_(catalogs_->slot<NpcDatabase>());
}

std::expected<std::shared_ptr<StagehandDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<StagehandDatabase>) {
    return load_resource_(catalogs_->slot<StagehandDatabase>());
}

std::expected<std::shared_ptr<VehicleDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<VehicleDatabase>) {
    return load_resource_(catalogs_->slot<VehicleDatabase>());
}

std::expected<std::shared_ptr<PlayerFactory const>, StarException>
ContentRuntime::read_(std::type_identity<PlayerFactory>) {
    return load_resource_(catalogs_->slot<PlayerFactory>());
}

std::expected<std::shared_ptr<EntityFactory const>, StarException>
ContentRuntime::read_(std::type_identity<EntityFactory>) {
    return load_resource_(catalogs_->slot<EntityFactory>());
}

std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException>
ContentRuntime::read_(std::type_identity<PatternedNameGenerator>) {
    return load_resource_(catalogs_->slot<PatternedNameGenerator>());
}

std::expected<std::shared_ptr<ItemDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ItemDatabase>) {
    return load_resource_(catalogs_->slot<ItemDatabase>());
}

std::expected<std::shared_ptr<MaterialDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<MaterialDatabase>) {
    return load_resource_(catalogs_->slot<MaterialDatabase>(),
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
    return load_resource_(catalogs_->slot<TerrainDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return TerrainDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<BiomeDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<BiomeDatabase>) {
    return load_resource_(catalogs_->slot<BiomeDatabase>());
}

std::expected<std::shared_ptr<LiquidsDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<LiquidsDatabase>) {
    return load_resource_(catalogs_->slot<LiquidsDatabase>(),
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
    return load_resource_(catalogs_->slot<StatusEffectDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return StatusEffectDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<DamageDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<DamageDatabase>) {
    return load_resource_(catalogs_->slot<DamageDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return DamageDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<ParticleDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ParticleDatabase>) {
    return load_resource_(catalogs_->slot<ParticleDatabase>());
}

std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<EffectSourceDatabase>) {
    return load_resource_(catalogs_->slot<EffectSourceDatabase>());
}

std::expected<std::shared_ptr<FunctionDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<FunctionDatabase>) {
    return load_resource_(catalogs_->slot<FunctionDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return FunctionDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<TreasureDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TreasureDatabase>) {
    return load_resource_(catalogs_->slot<TreasureDatabase>());
}

std::expected<std::shared_ptr<DungeonDefinitions const>, StarException>
ContentRuntime::read_(std::type_identity<DungeonDefinitions>) {
    return load_resource_(catalogs_->slot<DungeonDefinitions>());
}

std::expected<std::shared_ptr<TilesetDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TilesetDatabase>) {
    return load_resource_(catalogs_->slot<TilesetDatabase>());
}

std::expected<std::shared_ptr<StatisticsDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<StatisticsDatabase>) {
    return load_resource_(catalogs_->slot<StatisticsDatabase>());
}

std::expected<std::shared_ptr<EmoteProcessor const>, StarException>
ContentRuntime::read_(std::type_identity<EmoteProcessor>) {
    return load_resource_(catalogs_->slot<EmoteProcessor>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return EmoteProcessor::create(*source);
        });
    });
}

std::expected<std::shared_ptr<SpeciesDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<SpeciesDatabase>) {
    return load_resource_(catalogs_->slot<SpeciesDatabase>());
}

std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ImageMetadataDatabase>) {
    return load_resource_(catalogs_->slot<ImageMetadataDatabase>(),
                          [this]() -> std::expected<std::shared_ptr<ImageMetadataDatabase>,
                                                    StarException> {
                              return std::make_shared<ImageMetadataDatabase>(root_);
                          });
}

std::expected<std::shared_ptr<VersioningDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<VersioningDatabase>) {
    return load_resource_(catalogs_->slot<VersioningDatabase>());
}

std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<QuestTemplateDatabase>) {
    return load_resource_(catalogs_->slot<QuestTemplateDatabase>(), [this] {
        return get<Assets>().and_then([this](std::shared_ptr<Assets const> const& assets) {
            return QuestTemplateDatabase::create(*assets, logger_);
        });
    });
}

std::expected<std::shared_ptr<AiDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<AiDatabase>) {
    return load_resource_(catalogs_->slot<AiDatabase>());
}

std::expected<std::shared_ptr<TechDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TechDatabase>) {
    return load_resource_(catalogs_->slot<TechDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& assets) {
            return TechDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<CodexDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<CodexDatabase>) {
    return load_resource_(catalogs_->slot<CodexDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& assets) {
            return CodexDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<BehaviorDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<BehaviorDatabase>) {
    return load_resource_(catalogs_->slot<BehaviorDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> assets) {
            return BehaviorDatabase::create(std::move(assets));
        });
    });
}

std::expected<std::shared_ptr<TenantDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TenantDatabase>) {
    return load_resource_(catalogs_->slot<TenantDatabase>());
}

std::expected<std::shared_ptr<DanceDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<DanceDatabase>) {
    return load_resource_(catalogs_->slot<DanceDatabase>(), [this] {
        return get<Assets>().and_then([this](std::shared_ptr<Assets const> const& source) {
            return DanceDatabase::create(*source, logger_);
        });
    });
}

std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<SpawnTypeDatabase>) {
    return load_resource_(catalogs_->slot<SpawnTypeDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return SpawnTypeDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<RadioMessageDatabase>) {
    return load_resource_(catalogs_->slot<RadioMessageDatabase>());
}

std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<CollectionDatabase>) {
    return load_resource_(catalogs_->slot<CollectionDatabase>());
}

}  // namespace Star
