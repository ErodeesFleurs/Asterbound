import star.memory;
import star.json;
import star.json_extra;
import star.xx_hash;
import star.id_map;
import star.rect;
import star.map;
import star.set;
import star.spatial_hash_2d;
import star.casting;
import star.vector;
import star.game_types;
import star.strong_typedef;
import star.list;
import star.bi_map;
import star.data_stream;
import star.file;
import star.data_stream_extra;
import star.logging;
import star.btree;
import star.ordered_map;
import star.lru_cache;
import star.data_stream_devices;
import star.thread;
import star.btree_database;
import star.ordered_set;
import star.string;
import star.format;
import star.output_proxy;
import star.rpc_promise;
import star.random;
import star.perlin;
import star.weighted_pool;
import std;
import star.worker_pool;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.io_device;
import star.ref_ptr;
import star.listener;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.collision_block;
import star.item_descriptor;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.world_impl;
import star.interaction_types;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.world_storage;
import star.asset_source;
import star.assets;

import star.configuration;
import star.root;

import star.liquids_database;
import star.versioning_database;
import star.compression;
import star.material_database;
import star.entity_factory;

import star.entity_map;

import star.byte_array;
import star.algorithm;
namespace Star {

WorldChunks WorldStorage::get_world_chunks_update(WorldChunks const& oldChunks,
                                                  WorldChunks const& newChunks) {
    WorldChunks update;
    accumulate_world_chunks_update(update, oldChunks, newChunks);
    return update;
}

bool WorldStorage::accumulate_world_chunks_update(WorldChunks& pending,
                                                  WorldChunks const& oldChunks,
                                                  WorldChunks const& newChunks) {
    bool changed = false;
    for (auto const& key : oldChunks.key_view()) {
        if (!newChunks.contains(key)) {
            pending.insert_or_assign(key, std::nullopt);
            changed = true;
        }
    }
    for (auto const& [key, bytes] : newChunks) {
        auto previous = oldChunks.find(key);
        // A tombstone for a previously absent key is redundant; an empty payload is not.
        if (previous == oldChunks.end() ? bytes.has_value() : previous->second != bytes) {
            pending.insert_or_assign(key, bytes);
            changed = true;
        }
    }
    return changed;
}

std::expected<void, StarException>
WorldStorage::apply_world_chunks_update_to_file(Logger& logger, String const& file,
                                                WorldChunks const& update) {
    BTreeDatabase db(logger);
    auto operationResult1 = File::open(file, IOMode::ReadWrite);
    if (!operationResult1)
        return std::unexpected(std::move(operationResult1.error()));
    auto operationResult2 = open_database_(db, std::move(*operationResult1));
    if (!operationResult2)
        return std::unexpected(std::move(operationResult2.error()));
    for (auto const& pair : update) {
        if (pair.second) {
            auto operationResult1 = db.insert(pair.first, *pair.second);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        } else {
            auto operationResult1 = db.erase(pair.first);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    }
    return db.close(true);
}

std::expected<WorldChunks, StarException>
WorldStorage::get_world_chunks_from_file(Logger& logger, String const& file) {
    BTreeDatabase db(logger);
    auto operationResult1 = File::open(file, IOMode::Read);
    if (!operationResult1)
        return std::unexpected(std::move(operationResult1.error()));
    auto operationResult2 = open_database_(db, std::move(*operationResult1));
    if (!operationResult2)
        return std::unexpected(std::move(operationResult2.error()));
    WorldChunks chunks;
    auto read = db.for_all([&chunks](ByteArray const& key,
                                     ByteArray const& value) -> std::expected<void, StarException> {
        auto added = chunks.add(key, value);
        if (!added)
            return std::unexpected(std::move(added.error()));
        return {};
    });
    if (!read)
        return std::unexpected(std::move(read.error()));
    auto closed = db.close(true);
    if (!closed)
        return std::unexpected(std::move(closed.error()));
    return chunks;
}

std::expected<std::shared_ptr<WorldStorage>, StarException>
WorldStorage::create(Root& root, Vec2U const& worldSize, std::unique_ptr<IODevice> device,
                     std::shared_ptr<WorldGeneratorFacade> const& generatorFacade) {
    auto result = std::shared_ptr<WorldStorage>(new WorldStorage(root));
    auto initialized = result->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto& db = result->db_;
    result->tileArray_ = std::make_shared<ServerTileSectorArray>(worldSize);
    result->entityMap_ =
        std::make_shared<EntityMap>(worldSize, MIN_SERVER_ENTITY_ID, MAX_SERVER_ENTITY_ID);
    result->generatorFacade_ = generatorFacade;
    result->floatingDungeonWorld_ = false;
    {
        if (!device)
            return std::unexpected(
                WorldStorageException("Cannot create a world without a storage device"));
        auto operationResult1 = device->resize(0);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = open_database_(db, std::move(device));
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto metadataRecordKey = metadata_key_();
        if (!metadataRecordKey)
            return std::unexpected(std::move(metadataRecordKey.error()));
        auto serializedMetadata = write_world_metadata_(
            WorldMetadataStore{.worldSize = worldSize, .userMetadata = VersionedJson()});
        if (!serializedMetadata)
            return std::unexpected(std::move(serializedMetadata.error()));
        auto metadataInserted = db.insert((*metadataRecordKey), (*serializedMetadata));
        if (!metadataInserted)
            return std::unexpected(std::move(metadataInserted.error()));
    }
    {
        auto operationResult1 = db.commit();
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    return result;
}

std::expected<std::shared_ptr<WorldStorage>, StarException>
WorldStorage::create(Root& root, std::unique_ptr<IODevice> device,
                     std::shared_ptr<WorldGeneratorFacade> const& generatorFacade) {
    auto result = std::shared_ptr<WorldStorage>(new WorldStorage(root));
    auto initialized = result->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto& db = result->db_;
    result->generatorFacade_ = generatorFacade;
    result->floatingDungeonWorld_ = false;
    {
        auto operationResult1 = open_database_(db, std::move(device));
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    auto autofoundResult1 = metadata_key_();
    if (!autofoundResult1)
        return std::unexpected(std::move(autofoundResult1.error()));
    auto autofoundResult2 = db.find((*autofoundResult1));
    if (!autofoundResult2)
        return std::unexpected(std::move(autofoundResult2.error()));
    auto found = std::move((*autofoundResult2));
    if (!found)
        return std::unexpected(WorldStorageException("World storage metadata is missing"));
    auto autometadataResult1 = read_world_metadata_(*found);
    if (!autometadataResult1)
        return std::unexpected(std::move(autometadataResult1.error()));
    auto metadata = std::move((*autometadataResult1));
    auto worldSize = metadata.worldSize;
    result->tileArray_ = std::make_shared<ServerTileSectorArray>(worldSize);
    result->entityMap_ =
        std::make_shared<EntityMap>(worldSize, MIN_SERVER_ENTITY_ID, MAX_SERVER_ENTITY_ID);
    return result;
}

std::expected<std::shared_ptr<WorldStorage>, StarException>
WorldStorage::create(Root& root, WorldChunks const& chunks,
                     std::shared_ptr<WorldGeneratorFacade> const& generatorFacade) {
    auto result = std::shared_ptr<WorldStorage>(new WorldStorage(root));
    auto initialized = result->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto& db = result->db_;
    result->generatorFacade_ = generatorFacade;
    result->floatingDungeonWorld_ = false;
    {
        auto storageFile = File::ephemeral_file(root.random());
        if (!storageFile)
            return std::unexpected(std::move(storageFile.error()));
        auto databaseOpened = open_database_(db, std::move(*storageFile));
        if (!databaseOpened)
            return std::unexpected(std::move(databaseOpened.error()));
    }
    for (auto const& pair : chunks) {
        if (pair.second) {
            {
                auto operationResult1 = db.insert(pair.first, *pair.second);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
        }
    }
    auto autofoundResult1 = metadata_key_();
    if (!autofoundResult1)
        return std::unexpected(std::move(autofoundResult1.error()));
    auto autofoundResult2 = db.find((*autofoundResult1));
    if (!autofoundResult2)
        return std::unexpected(std::move(autofoundResult2.error()));
    auto found = std::move((*autofoundResult2));
    if (!found)
        return std::unexpected(WorldStorageException("World storage metadata is missing"));
    auto autometadataResult1 = read_world_metadata_(*found);
    if (!autometadataResult1)
        return std::unexpected(std::move(autometadataResult1.error()));
    auto metadata = std::move((*autometadataResult1));
    auto worldSize = metadata.worldSize;
    result->tileArray_ = std::make_shared<ServerTileSectorArray>(worldSize);
    result->entityMap_ =
        std::make_shared<EntityMap>(worldSize, MIN_SERVER_ENTITY_ID, MAX_SERVER_ENTITY_ID);
    return result;
}

WorldStorage::~WorldStorage() = default;

std::expected<void, StarException> WorldStorage::close() {
    if (db_.is_open()) {
        auto unloaded = unload_all(true);
        if (!unloaded)
            return std::unexpected(std::move(unloaded.error()));
        return db_.close(true);
    }
    return {};
}

std::expected<VersionedJson, StarException> WorldStorage::world_metadata() {
    auto autofoundResult1 = metadata_key_();
    if (!autofoundResult1)
        return std::unexpected(std::move(autofoundResult1.error()));
    auto autofoundResult2 = db_.find((*autofoundResult1));
    if (!autofoundResult2)
        return std::unexpected(std::move(autofoundResult2.error()));
    auto found = std::move((*autofoundResult2));
    if (!found)
        return std::unexpected(WorldStorageException("World storage metadata is missing"));
    auto autometadataResult1 = read_world_metadata_(*found);
    if (!autometadataResult1)
        return std::unexpected(std::move(autometadataResult1.error()));
    auto metadata = std::move((*autometadataResult1));
    return std::move(metadata.userMetadata);
}

std::expected<void, StarException> WorldStorage::set_world_metadata(VersionedJson const& metadata) {
    auto metadataRecordKey = metadata_key_();
    if (!metadataRecordKey)
        return std::unexpected(std::move(metadataRecordKey.error()));
    auto serializedMetadata =
        write_world_metadata_({.worldSize = Vec2U(tileArray_->size()), .userMetadata = metadata});
    if (!serializedMetadata)
        return std::unexpected(std::move(serializedMetadata.error()));
    auto metadataInserted = db_.insert((*metadataRecordKey), (*serializedMetadata));
    if (!metadataInserted)
        return std::unexpected(std::move(metadataInserted.error()));
    return {};
}

std::shared_ptr<ServerTileSectorArray> const& WorldStorage::tile_array() const {
    return tileArray_;
}

std::shared_ptr<EntityMap> const& WorldStorage::entity_map() const {
    return entityMap_;
}

std::optional<WorldStorage::Sector> WorldStorage::sector_for_position(Vec2I const& position) const {
    auto s = tileArray_->sector_for(position);
    if (tileArray_->sector_valid(s))
        return s;
    return {};
}

std::expected<List<WorldStorage::Sector>, StarException>
WorldStorage::sectors_for_region(RectI const& region) const {
    return tileArray_->valid_sectors_for(region);
}

std::optional<RectI> WorldStorage::region_for_sector(Sector sector) const {
    if (tileArray_->sector_valid(sector))
        return tileArray_->sector_region(sector);
    return {};
}

SectorLoadLevel WorldStorage::sector_load_level(Sector sector) const {
    return sectorMetadata_.value(sector).loadLevel;
}

std::optional<SectorGenerationLevel> WorldStorage::sector_generation_level(Sector sector) const {
    if (auto p = sectorMetadata_.find_ref(sector))
        return p->get().generationLevel;
    return {};
}

bool WorldStorage::sector_active(Sector sector) const {
    if (auto p = sectorMetadata_.find_ref(sector)) {
        if (p->get().loadLevel == SectorLoadLevel::Loaded &&
            p->get().generationLevel == SectorGenerationLevel::Complete)
            return true;
    }
    return false;
}

std::expected<void, StarException> WorldStorage::load_sector(Sector sector) {
    auto result = [&]() -> std::expected<void, StarException> {
        {
            auto operationResult1 = load_sector_to_level_(sector, SectorLoadLevel::Loaded);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        auto autottlResult1 = randomized_sector_ttl_();
        if (!autottlResult1)
            return std::unexpected(std::move(autottlResult1.error()));
        auto ttl = std::move((*autottlResult1));
        set_sector_time_to_live(sector, ttl);
        return {};
    }();
    if (!result)
        return std::unexpected(invalidate_(std::move(result.error()),
                                           Star::format("Failed to load sector {}", sector)));
    return result;
}

std::expected<void, StarException> WorldStorage::activate_sector(Sector sector) {
    auto result = [&]() -> std::expected<void, StarException> {
        {
            auto operationResult1 =
                generate_sector_to_level_(sector, SectorGenerationLevel::Complete);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        auto autottlResult1 = randomized_sector_ttl_();
        if (!autottlResult1)
            return std::unexpected(std::move(autottlResult1.error()));
        auto ttl = std::move((*autottlResult1));
        set_sector_time_to_live(sector, ttl);
        return {};
    }();
    if (!result)
        return std::unexpected(invalidate_(std::move(result.error()),
                                           Star::format("Failed to load sector {}", sector)));
    return result;
}

std::expected<void, StarException> WorldStorage::queue_sector_activation(Sector sector) {
    if (auto p = sectorMetadata_.find_ref(sector)) {
        auto ptimeToLiveResult1 = randomized_sector_ttl_();
        if (!ptimeToLiveResult1)
            return std::unexpected(std::move(ptimeToLiveResult1.error()));
        p->get().timeToLive = std::move((*ptimeToLiveResult1));
        // Don't bother queueing the sector if it is already fully loaded
        if (p->get().loadLevel == SectorLoadLevel::Loaded &&
            p->get().generationLevel == SectorGenerationLevel::Complete)
            return {};
    }

    auto p = generationQueue_.insert(sector, GenerationQueueEntry{generationQueueTimeToLive_});
    generationQueue_.move_to_front(p.first);
    return {};
}

std::expected<void, StarException> WorldStorage::trigger_terraform_sector(Sector sector) {
    auto result = [&]() -> std::expected<void, StarException> {
        {
            auto operationResult1 = load_sector_to_level_(sector, SectorLoadLevel::Loaded);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        if (auto p = sectorMetadata_.find_ref(sector)) {
            if (p->get().generationLevel < SectorGenerationLevel::Complete) {
                auto operationResult1 =
                    generate_sector_to_level_(sector, SectorGenerationLevel::Complete);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }

            p->get().generationLevel = SectorGenerationLevel::Terraform;
        } else {
            return std::unexpected(WorldStorageException(
                Star::format("Couldn't flag sector {} for terraforming; metadata unavailable",
                             sector)));
        }
        return {};
    }();
    if (!result)
        return std::unexpected(invalidate_(std::move(result.error()),
                                           Star::format("Failed to terraform sector {}", sector)));
    return result;
}

std::expected<RpcPromise<Vec2I>, StarException>
WorldStorage::enqueue_placement(List<BiomeItemDistribution> distributions,
                                std::optional<DungeonId> id) {
    return generatorFacade_->enqueue_placement(std::move(distributions), id);
}

std::optional<float> WorldStorage::sector_time_to_live(Sector sector,
                                                       SectorLoadLevel minimum) const {
    if (auto p = sectorMetadata_.find_ref(sector); p && p->get().loadLevel >= minimum)
        return p->get().timeToLive;
    return {};
}

bool WorldStorage::set_sector_time_to_live(Sector sector, float newTimeToLive) {
    if (auto p = sectorMetadata_.find_ref(sector)) {
        p->get().timeToLive = newTimeToLive;
        return true;
    }
    return false;
}

std::expected<std::optional<Vec2F>, StarException>
WorldStorage::find_unique_entity(String const& uniqueId) {
    if (auto entity = entityMap_->entity(entityMap_->unique_entity_id(uniqueId)))
        return entity->position();

    // Only return the unique index entry for the entity IF that stored sector is
    // not loaded, if the stored sector is loaded then the entity ought to have
    // been in the live entity map.
    auto index = get_unique_index_entry_(uniqueId);
    if (!index)
        return std::unexpected(std::move(index.error()));
    if (auto const& sectorAndPosition = *index) {
        if (sectorMetadata_.value(sectorAndPosition->first).loadLevel < SectorLoadLevel::Entities)
            return sectorAndPosition->second;
    }

    return {};
}

std::expected<EntityId, StarException> WorldStorage::load_unique_entity(String const& uniqueId) {
    EntityId entityId = entityMap_->unique_entity_id(uniqueId);
    if (entityId != NULL_ENTITY_ID)
        return entityId;

    auto index = get_unique_index_entry_(uniqueId);
    if (!index)
        return std::unexpected(std::move(index.error()));
    if (auto const& sectorAndPosition = *index) {
        auto loaded = load_sector(sectorAndPosition->first);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        return entityMap_->unique_entity_id(uniqueId);
    }

    return {};
}

std::expected<void, StarException>
WorldStorage::generate_queue(std::optional<std::size_t> sectorGenerationLevelLimit,
                             std::function<GenerationPriorityPositions()> const&
                                 collectPriorityPositions) {
    auto result = [&]() -> std::expected<void, StarException> {
        if (generationQueue_.size() > 1 && collectPriorityPositions) {
            auto const positions = collectPriorityPositions();
            if (!positions.empty()) {
                for (auto& [sector, entry] : generationQueue_) {
                    Vec2F const center = RectF(tileArray_->sector_region(sector)).center();
                    float distance = std::numeric_limits<float>::max();
                    for (auto const& position : positions)
                        distance = std::min(vmag(center - position), distance);
                    entry.sortKey = distance;
                }
                generationQueue_.sort([](auto const& a, auto const& b) {
                    return a.second.sortKey < b.second.sortKey;
                });
            }
        }

        while (!generationQueue_.empty()) {
            if (sectorGenerationLevelLimit && *sectorGenerationLevelLimit == 0)
                break;

            auto first = generationQueue_.first_key();
            if (!first)
                return std::unexpected(std::move(first.error()));
            auto autopResult1 =
                generate_sector_to_level_(first->get(), SectorGenerationLevel::Complete,
                                          sectorGenerationLevelLimit.value_or(npos));
            if (!autopResult1)
                return std::unexpected(std::move(autopResult1.error()));
            auto p = std::move((*autopResult1));

            if (p.first) {
                auto removed = generationQueue_.erase_front();
                if (!removed)
                    return std::unexpected(std::move(removed.error()));
            }
            if (sectorGenerationLevelLimit)
                *sectorGenerationLevelLimit -= p.second;
        }
        return {};
    }();
    if (!result)
        return std::unexpected(
            invalidate_(std::move(result.error()),
                        "WorldStorage generation failed while generating from queue"));
    return result;
}

std::expected<void, StarException>
WorldStorage::tick(float dt, std::optional<std::reference_wrapper<String const>> worldId) {
    auto result = [&]() -> std::expected<void, StarException> {
        // Tick down generation queue entries, and erase any that are expired.
        Star::erase_if(generationQueue_, [dt](auto& p) {
            p.second.timeToLive -= dt;
            return p.second.timeToLive <= 0.0f;
        });

        // Tick down sector TTL values
        for (auto& p : sectorMetadata_)
            p.second.timeToLive -= dt;

        // Loop over every loaded sector, figure out whether the sector needs to be
        // unloaded, kept alive by a keep-alive entity, or has any entities that need
        // to be stored because they moved into an entity-unloaded sector (zombies).
        auto factory = get_root_().entity_factory();
        if (!factory)
            return std::unexpected(std::move(factory.error()));
        unsigned unloaded = 0, skipped = 0;
        for (auto const& p : sectorMetadata_.pairs()) {
            auto const& sector = p.first;
            auto const& metadata = p.second;

            bool needsUnload = metadata.timeToLive <= 0.0f;

            // If it is not time to unload the sector, then we don't need to scan for
            // keep-alive entities.  If the sector is fully loaded, it can not have any
            // zombie entities.  If both of these are true, there is no work to do.
            if (!needsUnload && metadata.loadLevel == SectorLoadLevel::Entities)
                continue;

            bool keepAlive = false;
            List<std::shared_ptr<Entity>> zombieEntities;
            auto scanned =
                entityMap_
                    ->for_each_entity(RectF(tileArray_->sector_region(sector)),
                                      [&](std::shared_ptr<Entity> const& entity)
                                          -> std::expected<void, StarException> {
                                          if (belongs_in_sector_(sector, entity->position())) {
                                              if (!keepAlive) {
                                                  auto active =
                                                      generatorFacade_->entity_keep_alive(*this,
                                                                                          entity);
                                                  if (!active)
                                                      return std::unexpected(
                                                          std::move(active.error()));
                                                  if (*active) {
                                                      keepAlive = true;
                                                      return {};
                                                  }
                                              }
                                              if (metadata.loadLevel < SectorLoadLevel::Entities)
                                                  zombieEntities.push_back(entity);
                                          }
                                          return {};
                                      });
            if (!scanned)
                return std::unexpected(std::move(scanned.error()));

            if (keepAlive) {
                auto autottlResult1 = randomized_sector_ttl_();
                if (!autottlResult1)
                    return std::unexpected(std::move(autottlResult1.error()));
                auto ttl = std::move((*autottlResult1));
                set_sector_time_to_live(sector, ttl);
            } else if (needsUnload) {
                auto autodidUnloadResult1 = unload_sector_to_level_(sector, SectorLoadLevel::None);
                if (!autodidUnloadResult1)
                    return std::unexpected(std::move(autodidUnloadResult1.error()));
                auto didUnload = std::move((*autodidUnloadResult1));
                (didUnload ? unloaded : skipped)++;
            } else if (!zombieEntities.empty()) {
                List<std::shared_ptr<Entity>> zombiesToStore;
                List<std::shared_ptr<Entity>> zombiesToRemove;
                for (auto const& entity : zombieEntities) {
                    auto autopersistentResult1 = generatorFacade_->entity_persistent(*this, entity);
                    if (!autopersistentResult1)
                        return std::unexpected(std::move(autopersistentResult1.error()));
                    auto persistent = std::move((*autopersistentResult1));
                    if (persistent)
                        zombiesToStore.push_back(entity);
                    else
                        zombiesToRemove.push_back(entity);
                }

                for (auto const& entity : zombiesToRemove) {
                    entityMap_->remove_entity(entity->entity_id());
                    {
                        auto operationResult1 = generatorFacade_->destruct_entity(*this, entity);
                        if (!operationResult1)
                            return std::unexpected(std::move(operationResult1.error()));
                    }
                }

                if (!zombiesToStore.empty()) {
                    EntitySectorStore sectorStore;
                    auto autofoundResult1 = entity_sector_key_(sector);
                    if (!autofoundResult1)
                        return std::unexpected(std::move(autofoundResult1.error()));
                    auto autofoundResult2 = db_.find((*autofoundResult1));
                    if (!autofoundResult2)
                        return std::unexpected(std::move(autofoundResult2.error()));
                    auto found = std::move((*autofoundResult2));
                    if (found) {
                        auto sectorStoreResult1 = read_entity_sector_(*found);
                        if (!sectorStoreResult1)
                            return std::unexpected(std::move(sectorStoreResult1.error()));
                        sectorStore = std::move((*sectorStoreResult1));
                    }

                    UniqueIndexStore storedUniques;
                    for (auto const& entity : zombiesToStore) {
                        entityMap_->remove_entity(entity->entity_id());
                        {
                            auto operationResult1 =
                                generatorFacade_->destruct_entity(*this, entity);
                            if (!operationResult1)
                                return std::unexpected(std::move(operationResult1.error()));
                        }
                        if (auto uniqueId = entity->unique_id()) {
                            auto added = storedUniques.add(*uniqueId, {sector, entity->position()});
                            if (!added)
                                return std::unexpected(std::move(added.error()));
                        }
                        auto stored = (*factory)->store_versioned_entity(entity);
                        if (!stored)
                            return std::unexpected(std::move(stored.error()));
                        sectorStore.push_back(std::move(*stored));
                    }
                    {
                        auto operationResult1 = entity_sector_key_(sector);
                        if (!operationResult1)
                            return std::unexpected(std::move(operationResult1.error()));
                        auto operationResult2 = write_entity_sector_(sectorStore);
                        if (!operationResult2)
                            return std::unexpected(std::move(operationResult2.error()));
                        auto operationResult3 =
                            db_.insert((*operationResult1), (*operationResult2));
                        if (!operationResult3)
                            return std::unexpected(std::move(operationResult3.error()));
                    }
                    {
                        auto operationResult1 = merge_sector_uniques_(sector, storedUniques);
                        if (!operationResult1)
                            return std::unexpected(std::move(operationResult1.error()));
                    }
                }
            }
        }
        if (worldId) {
            this->get_root_().log_map().set(Star::format("server_{}_storage", worldId->get()),
                                            Star::format("{} active, {}/{} unloaded ({} held)",
                                                         sectorMetadata_.size(), unloaded,
                                                         skipped + unloaded, skipped));
        }
        return {};
    }();
    if (!result)
        return std::unexpected(
            invalidate_(std::move(result.error()), "WorldStorage exception during tick"));
    return result;
}

std::expected<void, StarException> WorldStorage::unload_all(bool force) {
    auto result = [&]() -> std::expected<void, StarException> {
        auto autostorageConfigResult1 = this->get_root_().assets();
        if (!autostorageConfigResult1)
            return std::unexpected(std::move(autostorageConfigResult1.error()));
        auto autostorageConfigResult2 = (*autostorageConfigResult1)->json("/worldstorage.config");
        if (!autostorageConfigResult2)
            return std::unexpected(std::move(autostorageConfigResult2.error()));
        auto storageConfig = std::move((*autostorageConfigResult2));
        auto sectors = sectorMetadata_.keys();

        // Entities can do some strange things during unload, such as repeatedly
        // creating new entities during uninit, or setting their bounding box null
        // or being entirely outside of the world geometry.  This limits the number
        // of tries to completely uninit and store all entities before giving up
        // and just letting some entities not be stored.
        if (entityMap_) {
            auto unsignedforceUnloadTriesResult1 = storageConfig.get_uint("forceUnloadTries");
            if (!unsignedforceUnloadTriesResult1)
                return std::unexpected(std::move(unsignedforceUnloadTriesResult1.error()));
            unsigned forceUnloadTries = std::move((*unsignedforceUnloadTriesResult1));
            for (unsigned i = 0; i < forceUnloadTries; ++i) {
                for (auto& sector : sectors) {
                    auto operationResult1 =
                        unload_sector_to_level_(sector, SectorLoadLevel::Tiles, force);
                    if (!operationResult1)
                        return std::unexpected(std::move(operationResult1.error()));
                }

                if (!force || entityMap_->size() == 0)
                    break;
            }
        }
        for (auto& sector : sectors) {
            auto operationResult1 = unload_sector_to_level_(sector, SectorLoadLevel::None, force);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }

        return {};
    }();
    if (!result)
        return std::unexpected(
            invalidate_(std::move(result.error()), "WorldStorage exception during unload"));
    return result;
}

std::expected<void, StarException> WorldStorage::sync() {
    auto result = [&]() -> std::expected<void, StarException> {
        for (auto const& pair : sectorMetadata_) {
            auto operationResult1 = sync_sector_(pair.first);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        {
            auto operationResult1 = db_.commit();
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        return {};
    }();
    if (!result)
        return std::unexpected(
            invalidate_(std::move(result.error()), "WorldStorage exception during sync"));
    return result;
}

std::expected<WorldChunks, StarException> WorldStorage::read_chunks() {
    auto result = [&]() -> std::expected<WorldChunks, StarException> {
        for (auto const& pair : sectorMetadata_) {
            auto operationResult1 = sync_sector_(pair.first);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }

        WorldChunks chunks;
        auto read =
            db_.for_all([&chunks](ByteArray const& k,
                                  ByteArray const& v) -> std::expected<void, StarException> {
                auto added = chunks.add(k, v);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                return {};
            });
        if (!read)
            return std::unexpected(std::move(read.error()));

        return chunks;
    }();
    if (!result)
        return std::unexpected(
            invalidate_(std::move(result.error()), "WorldStorage exception during readChunks"));
    return result;
}

bool WorldStorage::floating_dungeon_world() const {
    return floatingDungeonWorld_;
}

void WorldStorage::set_floating_dungeon_world(bool floatingDungeonWorld) {
    floatingDungeonWorld_ = floatingDungeonWorld;
}

WorldStorage::TileSectorStore::TileSectorStore()
    : tileSerializationVersion(ServerTile::CURRENT_SERIALIZATION_VERSION) {}

WorldStorage::SectorMetadata::SectorMetadata()
    : loadLevel(SectorLoadLevel::None),
      generationLevel(SectorGenerationLevel::None),
      timeToLive(0.0f) {}

std::expected<ByteArray, StarException> WorldStorage::metadata_key_() {
    DataStreamBuffer metadata(5);
    {
        auto operationResult1 = metadata.write(StoreType::Metadata);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    return metadata.take_data();
}

std::expected<WorldStorage::WorldMetadataStore, StarException>
WorldStorage::read_world_metadata_(ByteArray const& data) {
    auto autouncompressedResult1 = decompress(data);
    if (!autouncompressedResult1)
        return std::unexpected(std::move(autouncompressedResult1.error()));
    auto uncompressed = std::move((*autouncompressedResult1));
    DataStreamBuffer ds(std::move(uncompressed));

    WorldMetadataStore metadata;
    {
        auto operationResult1 = ds.read(metadata.worldSize);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.read(metadata.userMetadata);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = VersionedJson::read_sub_versioning(ds, metadata.userMetadata);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    return metadata;
}

std::expected<ByteArray, StarException>
WorldStorage::write_world_metadata_(WorldMetadataStore const& metadata) {
    DataStreamBuffer ds;
    {
        auto operationResult1 = ds.write(metadata.worldSize);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.write(metadata.userMetadata);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = VersionedJson::write_sub_versioning(ds, metadata.userMetadata);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    return compress(ds.data());
}

std::expected<ByteArray, StarException> WorldStorage::entity_sector_key_(Sector const& sector) {
    DataStreamBuffer ds(5);
    {
        auto operationResult1 = ds.write(StoreType::EntitySector);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.cwrite<std::uint16_t>(sector[0]);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.cwrite<std::uint16_t>(sector[1]);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    return ds.take_data();
}

std::expected<WorldStorage::EntitySectorStore, StarException>
WorldStorage::read_entity_sector_(ByteArray const& data) {
    auto autouncompressedResult1 = decompress(data);
    if (!autouncompressedResult1)
        return std::unexpected(std::move(autouncompressedResult1.error()));
    auto uncompressed = std::move((*autouncompressedResult1));
    DataStreamBuffer ds(std::move(uncompressed));
    auto autostoreResult1 = ds.read<EntitySectorStore>();
    if (!autostoreResult1)
        return std::unexpected(std::move(autostoreResult1.error()));
    auto store = std::move((*autostoreResult1));
    for (auto& entity : store) {
        {
            auto operationResult1 = VersionedJson::read_sub_versioning(ds, entity);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    }
    return store;
}

std::expected<ByteArray, StarException>
WorldStorage::write_entity_sector_(EntitySectorStore const& store) {
    DataStreamBuffer ds;
    {
        auto operationResult1 = ds.write(store);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    for (auto& entity : store) {
        {
            auto operationResult1 = VersionedJson::write_sub_versioning(ds, entity);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    }
    return compress(ds.data());
}

std::expected<ByteArray, StarException> WorldStorage::tile_sector_key_(Sector const& sector) {
    DataStreamBuffer ds(5);
    {
        auto operationResult1 = ds.write(StoreType::TileSector);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.cwrite<std::uint16_t>(sector[0]);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.cwrite<std::uint16_t>(sector[1]);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    return ds.take_data();
}

std::expected<WorldStorage::TileSectorStore, StarException>
WorldStorage::read_tile_sector_(ByteArray const& data) {
    auto& root = this->get_root_();
    auto materialDatabaseResult = root.material_database();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto matDatabase = std::move((*materialDatabaseResult));
    auto liquidsDatabase = root.liquids_database();
    if (!liquidsDatabase)
        return std::unexpected(std::move(liquidsDatabase.error()));
    auto autostorageConfigResult1 = root.assets();
    if (!autostorageConfigResult1)
        return std::unexpected(std::move(autostorageConfigResult1.error()));
    auto autostorageConfigResult2 = (*autostorageConfigResult1)->json("/worldstorage.config");
    if (!autostorageConfigResult2)
        return std::unexpected(std::move(autostorageConfigResult2.error()));
    auto storageConfig = std::move((*autostorageConfigResult2));

    auto autouncompressedResult1 = decompress(data);
    if (!autouncompressedResult1)
        return std::unexpected(std::move(autouncompressedResult1.error()));
    auto uncompressed = std::move((*autouncompressedResult1));
    DataStreamBuffer ds(std::move(uncompressed));
    TileSectorStore store;
    {
        auto operationResult1 = ds.vuread(store.generationLevel);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.vuread(store.tileSerializationVersion);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }

    store.tiles.reset(new TileArray());
    for (std::size_t y = 0; y < WORLD_SECTOR_SIZE; ++y) {
        for (std::size_t x = 0; x < WORLD_SECTOR_SIZE; ++x) {
            ServerTile tile;
            {
                auto operationResult1 = tile.read(ds, store.tileSerializationVersion);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }

            if (!matDatabase->is_valid_material_id(tile.foreground)) {
                auto tileforegroundResult1 = storageConfig.get_uint("replacementMaterialId");
                if (!tileforegroundResult1)
                    return std::unexpected(std::move(tileforegroundResult1.error()));
                tile.foreground = std::move((*tileforegroundResult1));
            }
            if (!matDatabase->is_valid_material_id(tile.background)) {
                auto tilebackgroundResult1 = storageConfig.get_uint("replacementMaterialId");
                if (!tilebackgroundResult1)
                    return std::unexpected(std::move(tilebackgroundResult1.error()));
                tile.background = std::move((*tilebackgroundResult1));
            }
            if (!matDatabase->is_valid_mod_id(tile.foregroundMod)) {
                auto tileforegroundModResult1 = storageConfig.get_uint("replacementModId");
                if (!tileforegroundModResult1)
                    return std::unexpected(std::move(tileforegroundModResult1.error()));
                tile.foregroundMod = std::move((*tileforegroundModResult1));
            }
            if (!matDatabase->is_valid_mod_id(tile.backgroundMod)) {
                auto tilebackgroundModResult1 = storageConfig.get_uint("replacementModId");
                if (!tilebackgroundModResult1)
                    return std::unexpected(std::move(tilebackgroundModResult1.error()));
                tile.backgroundMod = std::move((*tilebackgroundModResult1));
            }
            if (!(*liquidsDatabase)->is_valid_liquid_id(tile.liquid.liquid)) {
                auto replacementLiquidId = storageConfig.get_uint("replacementLiquidId");
                if (!replacementLiquidId)
                    return std::unexpected(std::move(replacementLiquidId.error()));
                LiquidId replacementLiquid = std::move((*replacementLiquidId));
                if (replacementLiquid == EMPTY_LIQUID_ID)
                    tile.liquid = LiquidStore();
                else
                    tile.liquid.liquid = replacementLiquid;
            }

            (*store.tiles)(x, y) = tile;
        }
    }

    return store;
}

std::expected<ByteArray, StarException>
WorldStorage::write_tile_sector_(TileSectorStore const& store) {
    DataStreamBuffer ds;
    {
        auto operationResult1 = ds.vuwrite(store.generationLevel);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.vuwrite(store.tileSerializationVersion);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((store.tiles));
    }
    for (std::size_t y = 0; y < WORLD_SECTOR_SIZE; ++y) {
        for (std::size_t x = 0; x < WORLD_SECTOR_SIZE; ++x) {
            auto written = (*store.tiles)(x, y).write(ds);
            if (!written)
                return std::unexpected(std::move(written.error()));
        }
    }
    return compress(ds.take_data());
}

std::expected<ByteArray, StarException> WorldStorage::unique_index_key_(String const& uniqueId) {
    DataStreamBuffer ds(5);
    {
        auto operationResult1 = ds.write(StoreType::UniqueIndex);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto indexWritten = ds.write(xx_hash32(uniqueId));
        if (!indexWritten)
            return std::unexpected(std::move(indexWritten.error()));
    }
    return ds.take_data();
}

std::expected<WorldStorage::UniqueIndexStore, StarException>
WorldStorage::read_unique_index_store_(ByteArray const& data) {
    auto autouncompressedResult1 = decompress(data);
    if (!autouncompressedResult1)
        return std::unexpected(std::move(autouncompressedResult1.error()));
    auto uncompressed = std::move((*autouncompressedResult1));
    return DataStreamBuffer::deserialize_map_container<
        UniqueIndexStore>(uncompressed.span(),
                          [](DataStream& ds, String& key,
                             SectorAndPosition& value) -> std::expected<void, StarException> {
                              if (auto keyRead = ds.read(key); !keyRead)
                                  return std::unexpected(std::move(keyRead.error()));
                              if (auto xRead = ds.cread<std::uint16_t>(value.first[0]); !xRead)
                                  return std::unexpected(std::move(xRead.error()));
                              if (auto yRead = ds.cread<std::uint16_t>(value.first[1]); !yRead)
                                  return std::unexpected(std::move(yRead.error()));
                              if (auto positionRead = ds.read(value.second); !positionRead)
                                  return std::unexpected(std::move(positionRead.error()));
                              return {};
                          });
}

std::expected<ByteArray, StarException>
WorldStorage::write_unique_index_store_(UniqueIndexStore const& store) {
    auto serialized = DataStreamBuffer::
        serialize_map_container(store,
                                [](DataStream& ds, String const& key,
                                   SectorAndPosition const& value)
                                    -> std::expected<void, StarException> {
                                    if (auto keyWritten = ds.write(key); !keyWritten)
                                        return std::unexpected(std::move(keyWritten.error()));
                                    if (auto xWritten = ds.cwrite<std::uint16_t>(value.first[0]);
                                        !xWritten)
                                        return std::unexpected(std::move(xWritten.error()));
                                    if (auto yWritten = ds.cwrite<std::uint16_t>(value.first[1]);
                                        !yWritten)
                                        return std::unexpected(std::move(yWritten.error()));
                                    if (auto positionWritten = ds.write(value.second);
                                        !positionWritten)
                                        return std::unexpected(std::move(positionWritten.error()));
                                    return {};
                                });
    if (!serialized)
        return std::unexpected(std::move(serialized.error()));
    return compress(*serialized);
}

std::expected<ByteArray, StarException> WorldStorage::sector_unique_key_(Sector const& sector) {
    DataStreamBuffer ds(5);
    {
        auto operationResult1 = ds.write(StoreType::SectorUniques);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.cwrite<std::uint16_t>(sector[0]);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = ds.cwrite<std::uint16_t>(sector[1]);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    return ds.take_data();
}

std::expected<WorldStorage::SectorUniqueStore, StarException>
WorldStorage::read_sector_unique_store_(ByteArray const& data) {
    auto autouncompressedResult1 = decompress(data);
    if (!autouncompressedResult1)
        return std::unexpected(std::move(autouncompressedResult1.error()));
    auto uncompressed = std::move((*autouncompressedResult1));
    return DataStreamBuffer::deserialize<SectorUniqueStore>(uncompressed.span());
}

std::expected<ByteArray, StarException>
WorldStorage::write_sector_unique_store_(SectorUniqueStore const& store) {
    auto autoserializedResult1 = DataStreamBuffer::serialize(store);
    if (!autoserializedResult1)
        return std::unexpected(std::move(autoserializedResult1.error()));
    auto serialized = std::move((*autoserializedResult1));
    return compress(serialized);
}

std::expected<void, StarException> WorldStorage::open_database_(BTreeDatabase& db,
                                                                std::unique_ptr<IODevice> device) {
    {
        auto operationResult1 = db.set_content_identifier("World4");
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = db.set_key_size(5);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = db.set_io_device(std::move(device));
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = db.set_block_size(2048);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = db.set_auto_commit(false);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = db.open();
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }

    if (db.content_identifier() != "World4" || db.key_size() != 5)
        return std::unexpected(
            WorldStorageException::format("World database format is too old or unrecognized!"));
    return {};
}

WorldStorage::WorldStorage(Root& root) : root_(root), db_(root.logger()) {}

std::expected<void, StarException> WorldStorage::initialize_() {
    auto autostorageConfigResult1 = this->get_root_().assets();
    if (!autostorageConfigResult1)
        return std::unexpected(std::move(autostorageConfigResult1.error()));
    auto autostorageConfigResult2 = (*autostorageConfigResult1)->json("/worldstorage.config");
    if (!autostorageConfigResult2)
        return std::unexpected(std::move(autostorageConfigResult2.error()));
    auto storageConfig = std::move((*autostorageConfigResult2));
    auto encodedSectorLifetime = storageConfig.get("sectorTimeToLive");
    if (!encodedSectorLifetime)
        return std::unexpected(std::move(encodedSectorLifetime.error()));
    auto decodedSectorLifetime = json_to_vec2f((*encodedSectorLifetime));
    if (!decodedSectorLifetime)
        return std::unexpected(std::move(decodedSectorLifetime.error()));
    sectorTimeToLive_ = std::move((*decodedSectorLifetime));
    auto configuredQueueLifetime = storageConfig.get_float("generationQueueTimeToLive");
    if (!configuredQueueLifetime)
        return std::unexpected(std::move(configuredQueueLifetime.error()));
    generationQueueTimeToLive_ = std::move((*configuredQueueLifetime));
    return {};
}

StarException WorldStorage::invalidate_(StarException error, std::string context) {
    auto rollback = db_.rollback();
    if (!rollback) {
        error =
            rollback.error().with_context(Star::format("Rollback failed after {}", error.what()));
    } else {
        auto closed = db_.close();
        if (!closed)
            error =
                closed.error().with_context(Star::format("Close failed after {}", error.what()));
    }
    return WorldStorageException(std::move(context), ExceptionDiagnostic(error));
}

bool WorldStorage::belongs_in_sector_(Sector const& sector, Vec2F const& position) const {
    WorldGeometry geometry(tileArray_->size());
    return RectF(tileArray_->sector_region(sector)).belongs(geometry.limit(position));
}

std::expected<float, StarException> WorldStorage::randomized_sector_ttl_() const {
    return this->get_root_().random().uniform_float(sectorTimeToLive_[0], sectorTimeToLive_[1]);
}

std::expected<std::pair<bool, std::size_t>, StarException>
WorldStorage::generate_sector_to_level_(Sector const& sector,
                                        SectorGenerationLevel targetGenerationLevel,
                                        std::size_t sectorGenerationLevelLimit) {
    if (!tileArray_->sector_valid(sector))
        return std::pair<bool, std::size_t>{false, 0};

    {
        auto operationResult1 = load_sector_to_level_(sector, SectorLoadLevel::Loaded);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }

    auto& metadata = sectorMetadata_[sector];

    if (targetGenerationLevel == SectorGenerationLevel::Complete &&
        metadata.generationLevel == SectorGenerationLevel::Terraform) {
        {
            auto operationResult1 = generatorFacade_->terraform_sector(*this, sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        metadata.generationLevel = SectorGenerationLevel::Complete;
        auto metadatatimeToLiveResult1 = randomized_sector_ttl_();
        if (!metadatatimeToLiveResult1)
            return std::unexpected(std::move(metadatatimeToLiveResult1.error()));
        metadata.timeToLive = std::move((*metadatatimeToLiveResult1));
        return std::pair<bool, std::size_t>{true, 1};
    }

    if (metadata.generationLevel >= targetGenerationLevel)
        return std::pair<bool, std::size_t>{true, 0};
    auto metadatatimeToLiveResult1 = randomized_sector_ttl_();
    if (!metadatatimeToLiveResult1)
        return std::unexpected(std::move(metadatatimeToLiveResult1.error()));
    metadata.timeToLive = std::move((*metadatatimeToLiveResult1));

    std::size_t totalGeneratedLevels = 0;
    for (std::uint8_t i = static_cast<std::uint8_t>(metadata.generationLevel) + 1;
         i <= static_cast<std::uint8_t>(targetGenerationLevel); ++i) {
        auto currentGeneration = static_cast<SectorGenerationLevel>(i);
        auto stepDownGeneration = static_cast<SectorGenerationLevel>(i - 1);

        if (stepDownGeneration != SectorGenerationLevel::None) {
            auto autoadjacentResult1 = adjacent_sectors_(sector);
            if (!autoadjacentResult1)
                return std::unexpected(std::move(autoadjacentResult1.error()));
            auto adjacent = std::move((*autoadjacentResult1));
            for (auto adjacentSector : adjacent) {
                auto autopResult1 =
                    generate_sector_to_level_(adjacentSector, stepDownGeneration,
                                              sectorGenerationLevelLimit - totalGeneratedLevels);
                if (!autopResult1)
                    return std::unexpected(std::move(autopResult1.error()));
                auto p = std::move((*autopResult1));
                totalGeneratedLevels += p.second;
                if (!p.first || totalGeneratedLevels >= sectorGenerationLevelLimit)
                    return std::pair<bool, std::size_t>{false, totalGeneratedLevels};
            }
        }
        {
            auto operationResult1 =
                generatorFacade_->generate_sector_level(*this, sector, currentGeneration);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        metadata.generationLevel = currentGeneration;

        ++totalGeneratedLevels;
        if (totalGeneratedLevels >= sectorGenerationLevelLimit)
            return std::pair<bool, std::size_t>{metadata.generationLevel == targetGenerationLevel,
                                                totalGeneratedLevels};
    }

    return std::pair<bool, std::size_t>{true, totalGeneratedLevels};
}

std::expected<void, StarException>
WorldStorage::load_sector_to_level_(Sector const& sector, SectorLoadLevel targetLoadLevel) {
    if (!tileArray_->sector_valid(sector))
        return {};
    auto factory = get_root_().entity_factory();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto& metadata = sectorMetadata_[sector];
    if (metadata.loadLevel >= targetLoadLevel)
        return {};
    auto metadatatimeToLiveResult1 = randomized_sector_ttl_();
    if (!metadatatimeToLiveResult1)
        return std::unexpected(std::move(metadatatimeToLiveResult1.error()));
    metadata.timeToLive = std::move((*metadatatimeToLiveResult1));
    for (std::uint8_t i = static_cast<std::uint8_t>(metadata.loadLevel) + 1;
         i <= static_cast<std::uint8_t>(targetLoadLevel); ++i) {
        auto currentLoad = static_cast<SectorLoadLevel>(i);
        auto stepDownLoad = static_cast<SectorLoadLevel>(i - 1);
        if (stepDownLoad != SectorLoadLevel::None) {
            auto autoadjacentResult1 = adjacent_sectors_(sector);
            if (!autoadjacentResult1)
                return std::unexpected(std::move(autoadjacentResult1.error()));
            auto adjacent = std::move((*autoadjacentResult1));
            for (auto adjacentSector : adjacent) {
                {
                    auto operationResult1 = load_sector_to_level_(adjacentSector, stepDownLoad);
                    if (!operationResult1)
                        return std::unexpected(std::move(operationResult1.error()));
                }
            }
        }
        if (currentLoad == SectorLoadLevel::Tiles) {
            auto autofoundResult1 = tile_sector_key_(sector);
            if (!autofoundResult1)
                return std::unexpected(std::move(autofoundResult1.error()));
            auto autofoundResult2 = db_.find((*autofoundResult1));
            if (!autofoundResult2)
                return std::unexpected(std::move(autofoundResult2.error()));
            auto found = std::move((*autofoundResult2));
            if (found) {
                auto autosectorStoreResult1 = read_tile_sector_(*found);
                if (!autosectorStoreResult1)
                    return std::unexpected(std::move(autosectorStoreResult1.error()));
                auto sectorStore = std::move((*autosectorStoreResult1));
                tileArray_->load_sector(sector, std::move(sectorStore.tiles));
                world_impl::invalidate_collision_cache(*tileArray_,
                                                       tileArray_->sector_region(sector));
                metadata.generationLevel = sectorStore.generationLevel;
            } else if (!tileArray_->is_sector_loaded(sector)) {
                tileArray_->load_default_sector(sector);
                world_impl::invalidate_collision_cache(*tileArray_,
                                                       tileArray_->sector_region(sector));
            }
            metadata.loadLevel = currentLoad;
            {
                auto operationResult1 =
                    generatorFacade_->sector_load_level_changed(*this, sector, currentLoad);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
        } else if (currentLoad == SectorLoadLevel::Entities) {
            List<std::shared_ptr<Entity>> addedEntities;
            auto autofoundResult1 = entity_sector_key_(sector);
            if (!autofoundResult1)
                return std::unexpected(std::move(autofoundResult1.error()));
            auto autofoundResult2 = db_.find((*autofoundResult1));
            if (!autofoundResult2)
                return std::unexpected(std::move(autofoundResult2.error()));
            auto found = std::move((*autofoundResult2));
            if (found) {
                auto autosectorStoreResult1 = read_entity_sector_(*found);
                if (!autosectorStoreResult1)
                    return std::unexpected(std::move(autosectorStoreResult1.error()));
                auto sectorStore = std::move((*autosectorStoreResult1));
                for (auto const& entityStore : sectorStore) {
                    auto entity = (*factory)->load_versioned_entity(entityStore);
                    if (entity) {
                        addedEntities.push_back(std::move(*entity));
                    } else {
                        auto logged = this->get_root_()
                                          .logger()
                                          .warn_exception(Star::format("Failed to deserialize "
                                                                       "entity in sector {}",
                                                                       sector),
                                                          ExceptionDiagnostic(entity.error()));
                        if (!logged)
                            return std::unexpected(std::move(logged.error()));
                        if (this->get_root_().logger().loggable(LogLevel::Debug)) {
                            auto stored = entityStore.to_json().repr();
                            if (!stored)
                                return std::unexpected(std::move(stored.error()));
                            if (auto details =
                                    this->get_root_().logger().debug("Stored entity: {}", *stored);
                                !details)
                                return std::unexpected(std::move(details.error()));
                        }
                    }
                }
            }
            UniqueIndexStore readUniques;
            for (auto const& entity : addedEntities) {
                {
                    auto operationResult1 = entityMap_->reserve_entity_id();
                    if (!operationResult1)
                        return std::unexpected(std::move(operationResult1.error()));
                    auto operationResult2 =
                        generatorFacade_->init_entity(*this, (*operationResult1), entity);
                    if (!operationResult2)
                        return std::unexpected(std::move(operationResult2.error()));
                }
                {
                    auto indexed = entityMap_->add_entity(entity);
                    if (!indexed) {
                        // initEntity registers tiles by id, not by object identity. If
                        // initialization reentered the world and the id is now in use,
                        // destructEntity could erase the other entity's tile record.
                        if (entityMap_->entity(entity->entity_id()))
                            return indexed;
                        auto cleaned = generatorFacade_->destruct_entity(*this, entity);
                        if (!cleaned)
                            return std::unexpected(
                                std::move(indexed.error())
                                    .with_related(cleaned.error(),
                                                  "Cleaning up rejected stored entity"));
                        return indexed;
                    }
                }
                if (auto uniqueId = entity->unique_id()) {
                    auto added = readUniques.add(*uniqueId, {sector, entity->position()});
                    if (!added)
                        return std::unexpected(std::move(added.error()));
                }
            }
            {
                auto operationResult1 = update_sector_uniques_(sector, readUniques);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
            metadata.loadLevel = currentLoad;
            {
                auto operationResult1 =
                    generatorFacade_->sector_load_level_changed(*this, sector, currentLoad);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
        }
    }
    return {};
}

std::expected<bool, StarException>
WorldStorage::unload_sector_to_level_(Sector const& sector, SectorLoadLevel targetLoadLevel,
                                      bool force) {
    if (!tileArray_->sector_valid(sector) || targetLoadLevel == SectorLoadLevel::Loaded)
        return true;

    auto& metadata = sectorMetadata_[sector];
    bool entitiesOverlap = false;
    if (entityMap_) {
        auto factory = get_root_().entity_factory();
        if (!factory)
            return std::unexpected(std::move(factory.error()));
        List<std::shared_ptr<Entity>> entitiesToStore;
        List<std::shared_ptr<Entity>> entitiesToRemove;
        auto autosectorEntitiesResult1 =
            entityMap_->entity_query(RectF(tileArray_->sector_region(sector)));
        if (!autosectorEntitiesResult1)
            return std::unexpected(std::move(autosectorEntitiesResult1.error()));
        auto sectorEntities = std::move((*autosectorEntitiesResult1));

        for (auto& entity : sectorEntities) {
            // Only store / remove entities who belong to this sector.  If an entity
            // overlaps with this sector but does not belong to it, we may not want to
            // completely unload it.
            auto position = entity->position();
            if (!belongs_in_sector_(sector, position)) {
                if (auto entitySector = sector_for_position(Vec2I(position))) {
                    if (auto p = sectorMetadata_.find_ref(*entitySector))
                        entitiesOverlap |= p->get().timeToLive > 0.0f;
                }
                continue;
            }

            auto boolkeepAliveResult1 = generatorFacade_->entity_keep_alive(*this, entity);
            if (!boolkeepAliveResult1)
                return std::unexpected(std::move(boolkeepAliveResult1.error()));
            bool keepAlive = std::move((*boolkeepAliveResult1));
            if (keepAlive && !force)
                return false;
            auto autopersistentResult1 = generatorFacade_->entity_persistent(*this, entity);
            if (!autopersistentResult1)
                return std::unexpected(std::move(autopersistentResult1.error()));
            auto persistent = std::move((*autopersistentResult1));

            if (persistent)
                entitiesToStore.push_back(std::move(entity));
            else
                entitiesToRemove.push_back(std::move(entity));
        }

        for (auto const& entity : entitiesToRemove) {
            entityMap_->remove_entity(entity->entity_id());
            {
                auto operationResult1 = generatorFacade_->destruct_entity(*this, entity);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
        }

        if (metadata.loadLevel == SectorLoadLevel::Entities || !entitiesToStore.empty()) {
            EntitySectorStore sectorStore;

            // If our current load level indicates that we might have entities that are
            // not loaded, we need to load and merge with them, otherwise we should be
            // overwriting them.
            if (metadata.loadLevel < SectorLoadLevel::Entities) {
                auto key = entity_sector_key_(sector);
                if (!key)
                    return std::unexpected(std::move(key.error()));
                auto found = db_.find(*key);
                if (!found)
                    return std::unexpected(std::move(found.error()));
                if (*found) {
                    auto stored = read_entity_sector_(**found);
                    if (!stored)
                        return std::unexpected(std::move(stored.error()));
                    sectorStore = std::move(*stored);
                }
            }

            UniqueIndexStore storedUniques;
            for (auto const& entity : entitiesToStore) {
                entityMap_->remove_entity(entity->entity_id());
                {
                    auto operationResult1 = generatorFacade_->destruct_entity(*this, entity);
                    if (!operationResult1)
                        return std::unexpected(std::move(operationResult1.error()));
                }
                auto position = entity->position();
                if (auto uniqueId = entity->unique_id()) {
                    auto added = storedUniques.add(*uniqueId, {sector, position});
                    if (!added)
                        return std::unexpected(std::move(added.error()));
                }
                auto stored = (*factory)->store_versioned_entity(entity);
                if (!stored)
                    return std::unexpected(std::move(stored.error()));
                sectorStore.push_back(std::move(*stored));
            }
            {
                auto operationResult1 = entity_sector_key_(sector);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
                auto operationResult2 = write_entity_sector_(sectorStore);
                if (!operationResult2)
                    return std::unexpected(std::move(operationResult2.error()));
                auto operationResult3 = db_.insert((*operationResult1), (*operationResult2));
                if (!operationResult3)
                    return std::unexpected(std::move(operationResult3.error()));
            }
            if (metadata.loadLevel < SectorLoadLevel::Entities) {
                auto operationResult1 = merge_sector_uniques_(sector, storedUniques);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            } else {
                auto operationResult1 = update_sector_uniques_(sector, storedUniques);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }

            if (metadata.loadLevel == SectorLoadLevel::Entities) {
                metadata.loadLevel = SectorLoadLevel::Tiles;
                {
                    auto operationResult1 =
                        generatorFacade_->sector_load_level_changed(*this, sector,
                                                                    SectorLoadLevel::Tiles);
                    if (!operationResult1)
                        return std::unexpected(std::move(operationResult1.error()));
                }
            }
        }
    }

    if (targetLoadLevel == SectorLoadLevel::None) {
        if (metadata.loadLevel > SectorLoadLevel::None && !entitiesOverlap) {
            TileSectorStore sectorStore;
            sectorStore.tiles = tileArray_->unload_sector(sector);
            world_impl::invalidate_collision_cache(*tileArray_, tileArray_->sector_region(sector));
            sectorStore.generationLevel = metadata.generationLevel;
            {
                auto operationResult1 = tile_sector_key_(sector);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
                auto operationResult2 = write_tile_sector_(sectorStore);
                if (!operationResult2)
                    return std::unexpected(std::move(operationResult2.error()));
                auto operationResult3 = db_.insert((*operationResult1), (*operationResult2));
                if (!operationResult3)
                    return std::unexpected(std::move(operationResult3.error()));
            }
            sectorMetadata_.remove(sector);
            {
                auto operationResult1 =
                    generatorFacade_->sector_load_level_changed(*this, sector,
                                                                SectorLoadLevel::None);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
            return true;
        }
        return false;
    }
    return true;
}

std::expected<void, StarException> WorldStorage::sync_sector_(Sector const& sector) {
    if (!tileArray_->sector_valid(sector))
        return {};
    auto factory = get_root_().entity_factory();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto& metadata = sectorMetadata_[sector];

    // Only sync the levels that we know are loaded.  It is possible that this
    // sector is at load level < Entities but has zombie entities in it,  but
    // storing those without unloading them will lead to duplication.  Zombie
    // entities will be unloaded in update eventually anyway.

    if (metadata.loadLevel >= SectorLoadLevel::Entities) {
        EntitySectorStore sectorStore;
        UniqueIndexStore storedUniques;
        auto autosectorEntitiesResult1 =
            entityMap_->entity_query(RectF(tileArray_->sector_region(sector)));
        if (!autosectorEntitiesResult1)
            return std::unexpected(std::move(autosectorEntitiesResult1.error()));
        auto sectorEntities = std::move((*autosectorEntitiesResult1));
        for (auto const& entity : sectorEntities) {
            if (!belongs_in_sector_(sector, entity->position()))
                continue;
            auto autopersistentResult1 = generatorFacade_->entity_persistent(*this, entity);
            if (!autopersistentResult1)
                return std::unexpected(std::move(autopersistentResult1.error()));
            auto persistent = std::move((*autopersistentResult1));

            if (persistent) {
                if (auto uniqueId = entity->unique_id()) {
                    auto added = storedUniques.add(*uniqueId, {sector, entity->position()});
                    if (!added)
                        return std::unexpected(std::move(added.error()));
                }
                auto stored = (*factory)->store_versioned_entity(entity);
                if (!stored)
                    return std::unexpected(std::move(stored.error()));
                sectorStore.push_back(std::move(*stored));
            }
        }
        {
            auto operationResult1 = entity_sector_key_(sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
            auto operationResult2 = write_entity_sector_(sectorStore);
            if (!operationResult2)
                return std::unexpected(std::move(operationResult2.error()));
            auto operationResult3 = db_.insert((*operationResult1), (*operationResult2));
            if (!operationResult3)
                return std::unexpected(std::move(operationResult3.error()));
        }
        {
            auto operationResult1 = update_sector_uniques_(sector, storedUniques);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    }

    if (metadata.loadLevel >= SectorLoadLevel::Tiles) {
        TileSectorStore sectorStore;
        sectorStore.tiles = tileArray_->copy_sector(sector);
        sectorStore.generationLevel = metadata.generationLevel;
        {
            auto operationResult1 = tile_sector_key_(sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
            auto operationResult2 = write_tile_sector_(sectorStore);
            if (!operationResult2)
                return std::unexpected(std::move(operationResult2.error()));
            auto operationResult3 = db_.insert((*operationResult1), (*operationResult2));
            if (!operationResult3)
                return std::unexpected(std::move(operationResult3.error()));
        }
    }
    return {};
}

std::expected<List<WorldStorage::Sector>, StarException>
WorldStorage::adjacent_sectors_(Sector const& sector) const {
    auto tiles = tileArray_->sector_region(sector);
    return tileArray_->valid_sectors_for(tiles.padded(WORLD_SECTOR_SIZE));
}

std::expected<void, StarException>
WorldStorage::update_sector_uniques_(Sector const& sector, UniqueIndexStore const& sectorUniques) {
    auto autofoundResult1 = sector_unique_key_(sector);
    if (!autofoundResult1)
        return std::unexpected(std::move(autofoundResult1.error()));
    auto autofoundResult2 = db_.find((*autofoundResult1));
    if (!autofoundResult2)
        return std::unexpected(std::move(autofoundResult2.error()));
    auto found = std::move((*autofoundResult2));
    if (found) {
        auto autooldSectorUniquesResult1 = read_sector_unique_store_(*found);
        if (!autooldSectorUniquesResult1)
            return std::unexpected(std::move(autooldSectorUniquesResult1.error()));
        auto oldSectorUniques = std::move((*autooldSectorUniquesResult1));
        for (auto const& uniqueId : oldSectorUniques) {
            if (!sectorUniques.contains(uniqueId)) {
                {
                    auto operationResult1 = remove_unique_index_entry_(uniqueId, sector);
                    if (!operationResult1)
                        return std::unexpected(std::move(operationResult1.error()));
                }
            }
        }
    }
    for (auto const& pair : sectorUniques) {
        {
            auto operationResult1 = set_unique_index_entry_(pair.first, pair.second);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    }
    if (sectorUniques.empty()) {
        {
            auto operationResult1 = sector_unique_key_(sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
            auto operationResult2 = db_.erase((*operationResult1));
            if (!operationResult2)
                return std::unexpected(std::move(operationResult2.error()));
        }
    } else {
        {
            auto operationResult1 = sector_unique_key_(sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
            auto operationResult2 =
                write_sector_unique_store_(HashSet<String>::from(sectorUniques.keys()));
            if (!operationResult2)
                return std::unexpected(std::move(operationResult2.error()));
            auto operationResult3 = db_.insert((*operationResult1), (*operationResult2));
            if (!operationResult3)
                return std::unexpected(std::move(operationResult3.error()));
        }
    }
    return {};
}

std::expected<void, StarException>
WorldStorage::merge_sector_uniques_(Sector const& sector, UniqueIndexStore const& sectorUniques) {
    SectorUniqueStore sectorUniqueStore;
    auto autofoundResult1 = sector_unique_key_(sector);
    if (!autofoundResult1)
        return std::unexpected(std::move(autofoundResult1.error()));
    auto autofoundResult2 = db_.find((*autofoundResult1));
    if (!autofoundResult2)
        return std::unexpected(std::move(autofoundResult2.error()));
    auto found = std::move((*autofoundResult2));
    if (found) {
        auto sectorUniqueStoreResult1 = read_sector_unique_store_(*found);
        if (!sectorUniqueStoreResult1)
            return std::unexpected(std::move(sectorUniqueStoreResult1.error()));
        sectorUniqueStore = std::move((*sectorUniqueStoreResult1));
    }
    for (auto const& pair : sectorUniques) {
        {
            auto operationResult1 = set_unique_index_entry_(pair.first, pair.second);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        sectorUniqueStore.add(pair.first);
    }
    if (sectorUniqueStore.empty()) {
        {
            auto operationResult1 = sector_unique_key_(sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
            auto operationResult2 = db_.erase((*operationResult1));
            if (!operationResult2)
                return std::unexpected(std::move(operationResult2.error()));
        }
    } else {
        {
            auto operationResult1 = sector_unique_key_(sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
            auto operationResult2 = write_sector_unique_store_(sectorUniqueStore);
            if (!operationResult2)
                return std::unexpected(std::move(operationResult2.error()));
            auto operationResult3 = db_.insert((*operationResult1), (*operationResult2));
            if (!operationResult3)
                return std::unexpected(std::move(operationResult3.error()));
        }
    }
    return {};
}

std::expected<std::optional<WorldStorage::SectorAndPosition>, StarException>
WorldStorage::get_unique_index_entry_(String const& uniqueId) {
    auto autofoundResult1 = unique_index_key_(uniqueId);
    if (!autofoundResult1)
        return std::unexpected(std::move(autofoundResult1.error()));
    auto autofoundResult2 = db_.find((*autofoundResult1));
    if (!autofoundResult2)
        return std::unexpected(std::move(autofoundResult2.error()));
    auto found = std::move((*autofoundResult2));
    if (found) {
        auto autoindexResult1 = read_unique_index_store_(*found);
        if (!autoindexResult1)
            return std::unexpected(std::move(autoindexResult1.error()));
        auto index = std::move((*autoindexResult1));
        return index.maybe(uniqueId);
    }
    return {};
}

std::expected<void, StarException>
WorldStorage::set_unique_index_entry_(String const& uniqueId,
                                      SectorAndPosition const& sectorAndPosition) {
    UniqueIndexStore uniqueIndex;
    auto autofoundResult1 = unique_index_key_(uniqueId);
    if (!autofoundResult1)
        return std::unexpected(std::move(autofoundResult1.error()));
    auto autofoundResult2 = db_.find((*autofoundResult1));
    if (!autofoundResult2)
        return std::unexpected(std::move(autofoundResult2.error()));
    auto found = std::move((*autofoundResult2));
    if (found) {
        auto uniqueIndexResult1 = read_unique_index_store_(*found);
        if (!uniqueIndexResult1)
            return std::unexpected(std::move(uniqueIndexResult1.error()));
        uniqueIndex = std::move((*uniqueIndexResult1));
    }
    auto inserted = uniqueIndex.insert(uniqueId, sectorAndPosition);
    if (!inserted.second) {
        if (inserted.first->second == sectorAndPosition)
            return {};
        inserted.first->second = sectorAndPosition;
    }
    {
        auto operationResult1 = unique_index_key_(uniqueId);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
        auto operationResult2 = write_unique_index_store_(uniqueIndex);
        if (!operationResult2)
            return std::unexpected(std::move(operationResult2.error()));
        auto operationResult3 = db_.insert((*operationResult1), (*operationResult2));
        if (!operationResult3)
            return std::unexpected(std::move(operationResult3.error()));
    }
    return {};
}

std::expected<void, StarException> WorldStorage::remove_unique_index_entry_(String const& uniqueId,
                                                                            Sector const& sector) {
    auto autofoundResult1 = unique_index_key_(uniqueId);
    if (!autofoundResult1)
        return std::unexpected(std::move(autofoundResult1.error()));
    auto autofoundResult2 = db_.find((*autofoundResult1));
    if (!autofoundResult2)
        return std::unexpected(std::move(autofoundResult2.error()));
    auto found = std::move((*autofoundResult2));
    if (found) {
        auto autouniqueIndexResult1 = read_unique_index_store_(*found);
        if (!autouniqueIndexResult1)
            return std::unexpected(std::move(autouniqueIndexResult1.error()));
        auto uniqueIndex = std::move((*autouniqueIndexResult1));
        if (auto position = uniqueIndex.maybe(uniqueId)) {
            if (position->first == sector) {
                uniqueIndex.remove(uniqueId);
                if (uniqueIndex.empty()) {
                    {
                        auto operationResult1 = unique_index_key_(uniqueId);
                        if (!operationResult1)
                            return std::unexpected(std::move(operationResult1.error()));
                        auto operationResult2 = db_.erase((*operationResult1));
                        if (!operationResult2)
                            return std::unexpected(std::move(operationResult2.error()));
                    }
                } else {
                    {
                        auto operationResult1 = unique_index_key_(uniqueId);
                        if (!operationResult1)
                            return std::unexpected(std::move(operationResult1.error()));
                        auto operationResult2 = write_unique_index_store_(uniqueIndex);
                        if (!operationResult2)
                            return std::unexpected(std::move(operationResult2.error()));
                        auto operationResult3 =
                            db_.insert((*operationResult1), (*operationResult2));
                        if (!operationResult3)
                            return std::unexpected(std::move(operationResult3.error()));
                    }
                }
            }
        }
    }
    return {};
}

}  // namespace Star
