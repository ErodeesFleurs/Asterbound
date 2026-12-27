import star.memory;
import star.json;
import star.json_codec;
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
import star.performance;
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
import star.execution;
import star.world_pressure;
import star.task;
#if defined(STAR_ENABLE_STDEXEC)
import stdexec;
import star.stdexec;
#endif
import star.asset_source;
import star.assets;

import star.configuration;
import star.world_services;
import star.content_runtime;

import star.liquids_database;
import star.versioning_database;
import star.compression;
import star.material_database;
import star.entity_factory;

import star.entity_map;
import star.simulation_boundary;

import star.byte_array;
import star.algorithm;
namespace Star {
struct WorldStorage::PrefetchState {
    // Only the owner changes the slots. Cancelled jobs retain their reservation
    // until completion; rapidly changing player windows cannot grow the queue.
    enum class Phase { Loading, Ready, Retiring };
    struct Request {
        Request(WorldPressure& pressure, Sector sector, std::uint64_t publication)
            : memory(pressure, SLOT_BYTES),
              sector(sector),
              publication(publication) {}
        WorldPressure::Reservation memory;
        Sector const sector;
        std::uint64_t const publication;
        std::stop_source stop;
        // Either demand wins before dispatch, or the worker owns a DB read.
        enum class Read { Queued, Issued, Superseded };
        std::atomic<Read> read{Read::Queued};
        bool claim(Read next) {
            auto expected = Read::Queued;
            return read.compare_exchange_strong(expected, next);
        }
        std::chrono::steady_clock::duration decodeTime{};
        void retire() {
            if (stop.request_stop())
                performance::counter(performance::Metric::PrefetchCancelled, 1);
        }
        std::optional<TileSectorStore> tiles;
        std::atomic<bool> done = false;
        Phase phase() const {
            if (stop.stop_requested())
                return Phase::Retiring;
            return done.load(std::memory_order_acquire) ? Phase::Ready : Phase::Loading;
        }
    };
    static constexpr std::size_t MAX_BYTES = 8 * 1024 * 1024;
    static constexpr std::size_t CAPACITY = 8;
    static constexpr std::size_t SLOT_BYTES = MAX_BYTES / CAPACITY;
    static_assert(sizeof(TileArray) < SLOT_BYTES);
    std::array<std::shared_ptr<Request>, CAPACITY> slots;
    std::uint64_t residentBudget = 256u << 20;
    // Owner-only history. Timing and worker availability may change IO
    // speculation but must never choose which sectors simulate or unload.
    unsigned window = 4;
    unsigned uses = 0;
    unsigned hits = 0;
    unsigned costly = 0;
    void observe(bool hit, std::chrono::steady_clock::duration decodeTime = {}) {
        hits += hit;
        costly += decodeTime > std::chrono::milliseconds(2);
        if (++uses == 8) {
            if (costly >= 4 && window > 2)
                --window;
            else if (hits >= 4 && window < CAPACITY)
                ++window;
            else if (hits < 2 && window > 2)
                --window;
            hits = uses = costly = 0;
        }
    }
    std::size_t allowance(std::size_t resident, bool moving) const {
        if (resident >= residentBudget)
            return 0;
        std::size_t busy = 0;
        for (auto const& slot : slots)
            if (slot && slot->phase() != Phase::Ready)
                ++busy;
        auto target = moving ? window : std::min(window, 3u);
        if (busy >= CAPACITY / 2)
            target = std::min(target, 3u);
        return std::min<std::size_t>(target, (residentBudget - resident) / SLOT_BYTES);
    }
    // Only the owner retires slots. Even discarded reads count against the
    // budget until their worker can no longer publish a decoded tile array.
    void reconcile(std::span<Sector const> wanted, std::uint64_t publication) {
        for (auto& slot : slots) {
            if (!slot)
                continue;
            if (slot->publication != publication ||
                std::ranges::find(wanted, slot->sector) == wanted.end())
                slot->retire();
            if (slot->stop.stop_requested() && slot->done.load(std::memory_order_acquire))
                slot.reset();
        }
    }
    struct Pipeline {
        Pipeline(WorkerScheduler disk, WorkerScheduler cpu) : reads(disk), decodes(cpu) {}
        ExecutionScope reads;
        ExecutionScope decodes;

        Task<void> load(Request& request, BTreeDatabase& database, ByteArray key,
                        ContentSnapshot snapshot);
    };
    std::optional<Pipeline> pipeline;
    bool closed = false;
};

// One owner capture, one ordered writer. Nothing in an encoder refers to live
// tiles, Lua, a content binding or an entity. The owner may continue editing
// while the writer exclusively borrows the transaction and the sealed records.
struct WorldStorage::SaveState {
    // A save running on its destination must never wait on its own pool.
    // Keep inline work cold: publication still waits for every encoder.
    template <typename T, typename Work>
    static Task<T> save_task(bool runHere, ExecutionScope const& scope, Work work) {
        if (!runHere)
            return schedule<T>(scope, std::move(work));
        return Task<T>::defer([work = std::move(work)](TaskReceiver<T> done, std::stop_token stop) {
            (void)done(work(stop));
        });
    }

    using M = performance::Metric;
    struct Image {
        SectorGenerationLevel level = SectorGenerationLevel::None;
        std::vector<ServerTile::Snapshot> tiles{};
        ByteArray raw{};
        UniqueIndexStore uniques{};
        std::size_t indexBytes = 0;

        std::size_t bytes() const {
            return tiles.size() * sizeof(ServerTile::Snapshot) + raw.size() + indexBytes;
        }
        [[nodiscard]] TaskResult<ByteArray> encode(std::stop_token stop) const {
            performance::Span span(M::SaveEncode);
            if (tiles.empty())
                return compress(raw);
            DataStreamBuffer stream;
            if (auto written = stream.vuwrite(level); !written)
                return std::unexpected(std::move(written.error()));
            if (auto written = stream.vuwrite(ServerTile::CURRENT_SERIALIZATION_VERSION); !written)
                return std::unexpected(std::move(written.error()));
            // Adjacent equal cells have identical complete wire records. Reuse
            // the encoded cell, not a material-only key or a new disk format.
            auto bytes = stream.take_data();
            bytes.reserve(bytes.size() + tiles.size() * sizeof(ServerTile::Snapshot));
            for (std::size_t i = 0; i < tiles.size();) {
                if (stop.stop_requested())
                    return std::unexpected(TaskStopped{});
                auto const& tile = tiles[i];
                stream.clear();
                if (auto written = tile.write(stream); !written)
                    return std::unexpected(std::move(written.error()));
                do {
                    bytes.append(stream.data());
                } while (++i < tiles.size() && tiles[i] == tile);
            }
            return compress(bytes);
        }
    };
    struct Record {
        StoreType type;
        ByteArray key;
        Sector sector;
        Image image;
        ByteArray encoded;
    };

    // Keep a bounded exact baseline, never a hash-only dirty decision. The
    // budget excludes transient codec scratch and an indivisible large record.
    explicit SaveState(WorldPressure& shared)
        : pressure(shared),
          memory(shared),
          encodedMemory(shared) {}
    WorldPressure& pressure;
    WorldPressure::Reservation memory;
    WorldPressure::Reservation encodedMemory;
    std::size_t budget = 16u << 20;
    std::size_t cachedBytes = 0;
    std::size_t batchBytes = 0;
    HashMap<ByteArray, Image> baseline;
    List<Sector> orderedSectors;
    bool orderInvalidated = false;
    // Per-record trace events can evict the timing samples of the very same
    // save from the owner's ring. Publish one clean count per kind per batch.
    std::array<std::int64_t, 3> skipped{};
    std::vector<Record> records;
    std::optional<ExecutionScope> io;
    std::optional<TaskFuture<void>> active;
    std::uint64_t revision = 0;
    bool again = false;
    std::optional<VersionedJson> nextMetadata;
    std::optional<StarException> failure;

    void forget(ByteArray const& key) {
        auto previous = baseline.find(key);
        if (previous != baseline.end()) {
            cachedBytes -= sizeof(Image) + previous->second.bytes();
            baseline.erase(previous);
            memory.resize(cachedBytes + batchBytes);
        }
    }
    void clear_cache() {
        baseline.clear();
        cachedBytes = 0;
        memory.resize(batchBytes);
    }
    void acknowledge() {
        for (auto& record : records) {
            forget(record.key);
            auto bytes = sizeof(Image) + record.image.bytes();
            if (bytes + cachedBytes <= budget && !pressure.memory_pressure()) {
                cachedBytes += bytes;
                baseline.insert(std::move(record.key), std::move(record.image));
            }
        }
        records.clear();
        encodedMemory.resize(0);
        batchBytes = 0;
        memory.resize(cachedBytes);
    }
    static performance::Metric clean_metric(StoreType type) {
        return type == StoreType::TileSector     ? M::SaveCleanTiles
               : type == StoreType::EntitySector ? M::SaveCleanEntities
                                                 : M::SaveCleanMetadata;
    }
    void skip(StoreType type) {
        if (performance::ENABLED)
            ++skipped[static_cast<std::size_t>(type)];
    }
    void report_skipped() {
        if (performance::ENABLED) {
            for (auto type :
                 {StoreType::Metadata, StoreType::TileSector, StoreType::EntitySector}) {
                auto count = std::exchange(skipped[static_cast<std::size_t>(type)], 0);
                if (count)
                    performance::counter(clean_metric(type), count, revision);
            }
        }
    }
    void append(Record record) {
        batchBytes += sizeof(Record) + record.image.bytes();
        memory.resize(cachedBytes + batchBytes);
        records.push_back(std::move(record));
    }
    void capture_raw(StoreType type, ByteArray key, ByteArray bytes, Sector sector = {},
                     UniqueIndexStore uniques = {}) {
        // A stationary serialized body does not imply a stationary unique ID.
        auto previous = baseline.find(key);
        if (previous != baseline.end() && previous->second.raw == bytes &&
            previous->second.uniques == uniques) {
            skip(type);
            return;
        }
        Image image{.raw = std::move(bytes), .uniques = std::move(uniques)};
        for (auto const& [id, location] : image.uniques)
            image.indexBytes += sizeof(location) + sizeof(String) + id.utf8_size();
        append({type, std::move(key), sector, std::move(image), {}});
    }
    void capture_tiles(Sector sector, ByteArray key, SectorGenerationLevel level,
                       TileArray const& block) {
        auto previous = baseline.find(key);
        bool same = previous != baseline.end() && previous->second.level == level;
        Image image{.level = level};
        // A caller may retain a mutable sector reference across saves. Compare
        // every persisted field, including the backing cells of clipped sectors.
        for (std::size_t y = 0; y < WORLD_SECTOR_SIZE; ++y) {
            for (std::size_t x = 0; x < WORLD_SECTOR_SIZE; ++x) {
                auto tile = block(x, y).snapshot();
                if (same) {
                    auto index = y * WORLD_SECTOR_SIZE + x;
                    auto const& old = previous->second.tiles;
                    if (tile == old[index])
                        continue;
                    image.tiles.reserve(old.size());
                    image.tiles.insert(image.tiles.end(), old.begin(), old.begin() + index);
                    same = false;
                } else if (image.tiles.empty()) {
                    image.tiles.reserve(WORLD_SECTOR_SIZE * WORLD_SECTOR_SIZE);
                }
                image.tiles.push_back(tile);
            }
        }
        if (same)
            skip(StoreType::TileSector);
        else
            append({StoreType::TileSector, std::move(key), sector, std::move(image), {}});
    }

    Task<void> publish(Task<void> encoders, Task<void> writer) {
        WorldPressure::Save pending(pressure);
        auto prepareWrite = [&]() noexcept {
            std::size_t encodedBytes = 0;
            for (auto const& record : records)
                encodedBytes += record.encoded.size();
            encodedMemory.resize(encodedBytes);
            return std::move(writer);
        };
#if defined(STAR_ENABLE_STDEXEC)
        // Keep the ordered, all-retired encoder join. Only value completion
        // transfers the cold writer to the IO domain.
        auto pipeline = as_stdexec_sender(std::move(encoders)) | stdexec::let_value([&]() noexcept {
                            return as_stdexec_sender(prepareWrite());
                        });
        co_return co_await await_sender<void>(std::move(pipeline));
#else
        auto encoded = co_await std::move(encoders);
        if (!encoded)
            co_return std::unexpected(std::move(encoded.error()));
        co_return co_await prepareWrite();
#endif
    }

    // Spills stage a prefix without publishing the root. Only the last task of
    // an autosave may commit, after all prior batches have succeeded.
    [[nodiscard]] std::expected<void, StarException> submit(WorldStorage& owner, bool commit) {
        auto cpu = owner.services_.execution.scheduler();
        if (!cpu)
            return std::unexpected(std::move(cpu.error()));
        auto disk = owner.services_.execution.scheduler(ExecutionDomain::Io);
        if (!disk)
            return std::unexpected(std::move(disk.error()));
        if (!owner.saveScope_)
            owner.saveScope_.emplace(*cpu);
        if (!io)
            io.emplace(*disk);
        report_skipped();
        performance::counter(M::SaveSnapshotBytes, batchBytes, revision);
        std::vector<Task<void>> work;
        // Coarsen submissions under pressure without serializing a whole
        // world's compression behind a single worker. Keep input error order.
        std::size_t width = pressure.storage_pressure() ? 8 : 1;
        work.reserve((records.size() + width - 1) / width);
        bool const writeHere = disk->is_current();
        bool const encodeHere = writeHere || cpu->is_current();
        std::span remaining(records);
        while (!remaining.empty()) {
            auto group = remaining.first(std::min(width, remaining.size()));
            remaining = remaining.subspan(group.size());
            auto encode = [group](std::stop_token stop) -> TaskResult<void> {
                for (auto& record : group) {
                    auto data = record.image.encode(stop);
                    if (!data)
                        return std::unexpected(std::move(data.error()));
                    record.encoded = std::move(*data);
                }
                return {};
            };
            work.push_back(save_task<void>(encodeHere, *owner.saveScope_, encode));
        }
        auto write = [this, &owner, commit](std::stop_token stop) -> TaskResult<void> {
            {
                performance::Span span(M::SaveWrite);
                for (auto const& record : records) {
                    if (stop.stop_requested())
                        return std::unexpected(TaskStopped{});
                    if (auto stored = owner.write_changed_(record.type, record.key, record.encoded);
                        !stored)
                        return std::unexpected(std::move(stored.error()));
                    if (record.type == StoreType::EntitySector) {
                        auto updated =
                            owner.update_sector_uniques_(record.sector, record.image.uniques);
                        if (!updated)
                            return std::unexpected(std::move(updated.error()));
                    }
                }
            }
            if (commit) {
                performance::Span span(M::SaveCommit);
                if (auto result = owner.db_.commit(); !result)
                    return std::unexpected(std::move(result.error()));
            }
            return {};
        };
        auto writer = save_task<void>(writeHere, *io, write);
        active.emplace(publish(when_all(std::move(work)), std::move(writer)));
        return {};
    }
};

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

std::expected<std::unique_ptr<WorldStorage>, StarException>
WorldStorage::create(WorldServices const& services, Vec2U const& worldSize,
                     std::unique_ptr<IODevice> device,
                     std::shared_ptr<WorldGeneratorFacade> const& generatorFacade) {
    auto result = std::unique_ptr<WorldStorage>(new WorldStorage(services));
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

std::expected<std::unique_ptr<WorldStorage>, StarException>
WorldStorage::create(WorldServices const& services, std::unique_ptr<IODevice> device,
                     std::shared_ptr<WorldGeneratorFacade> const& generatorFacade) {
    auto result = std::unique_ptr<WorldStorage>(new WorldStorage(services));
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

std::expected<std::unique_ptr<WorldStorage>, StarException>
WorldStorage::create(WorldServices const& services, WorldChunks const& chunks,
                     std::shared_ptr<WorldGeneratorFacade> const& generatorFacade) {
    auto result = std::unique_ptr<WorldStorage>(new WorldStorage(services));
    auto initialized = result->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto& db = result->db_;
    result->generatorFacade_ = generatorFacade;
    result->floatingDungeonWorld_ = false;
    {
        auto storageFile = File::ephemeral_file(services.random);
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

WorldStorage::~WorldStorage() {
    (void)drain_prefetches_();
    (void)discard_pending_saves_();
}

std::expected<void, StarException> WorldStorage::close() {
    if (saves_->failure)
        return {};
    if (auto drained = await_save_(); !drained)
        return std::unexpected(invalidate_(std::move(drained.error()), "Autosave before close"));
    if (saves_->nextMetadata) {
        auto metadata = std::exchange(saves_->nextMetadata, {});
        if (auto stored = set_world_metadata(*metadata); !stored)
            return std::unexpected(invalidate_(std::move(stored.error()), "Metadata before close"));
    }
    saves_->again = false;
    if (auto drained = drain_prefetches_(); !drained)
        return std::unexpected(invalidate_(std::move(drained.error()), "Prefetch before close"));
    if (db_.is_open()) {
        if (auto flushed = flush_pending_saves_(); !flushed)
            return std::unexpected(
                invalidate_(std::move(flushed.error()), "WorldStorage flush failed before close"));
        auto unloaded = unload_all(true);
        if (!unloaded)
            return std::unexpected(std::move(unloaded.error()));
        if (auto flushed = flush_pending_saves_(); !flushed)
            return std::unexpected(
                invalidate_(std::move(flushed.error()), "WorldStorage flush failed after unload"));
        saves_->clear_cache();
        if (auto closed = db_.close(true); !closed)
            return std::unexpected(invalidate_(std::move(closed.error()), "WorldStorage close"));
    }
    return {};
}

std::expected<VersionedJson, StarException> WorldStorage::world_metadata() {
    if (auto drained = await_save_(); !drained)
        return std::unexpected(
            invalidate_(std::move(drained.error()), "Autosave before metadata read"));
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

namespace {
constexpr std::size_t MOD_BUCKET_BYTES = 8u << 20;
}

// World databases have five-byte keys. As with unique IDs, keep full names
// in the value so that a hash collision never aliases another mod's data.
std::expected<std::pair<ByteArray, JsonObject>, StarException>
WorldStorage::mod_bucket_(String const& name) {
    if (name.empty() || name.utf8().size() > 512)
        return std::unexpected(WorldStorageException("Mod data keys require 1 to 512 UTF-8 bytes"));
    if (auto drained = await_save_(); !drained)
        return std::unexpected(invalidate_(std::move(drained.error()), "Autosave before mod data"));
    DataStreamBuffer key(5);
    if (auto tag = key.write(StoreType::ModData); !tag)
        return std::unexpected(std::move(tag.error()));
    if (auto index = key.write(xx_hash32(name)); !index)
        return std::unexpected(std::move(index.error()));
    auto found = db_.find(key.data());
    if (!found)
        return std::unexpected(std::move(found.error()));
    if (!*found)
        return std::pair{key.take_data(), JsonObject{}};
    auto bytes = decompress((**found).span(), MOD_BUCKET_BYTES);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    DataStreamReader stream(bytes->span());
    auto record = stream.read<Json>();
    if (!record)
        return std::unexpected(std::move(record.error()));
    auto end = stream.at_end();
    if (!end || !*end || !record->is_type(Json::Type::Object))
        return std::unexpected(WorldStorageException("Invalid mod data bucket"));
    auto entries = record->as<JsonObject>();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    return std::pair{key.take_data(), std::move(*entries)};
}

std::expected<Json, StarException> WorldStorage::mod_data(String const& key, Json const& def) {
    auto bucket = mod_bucket_(key);
    if (!bucket)
        return std::unexpected(std::move(bucket.error()));
    return bucket->second.value(key, def);
}

std::expected<void, StarException> WorldStorage::set_mod_data(String const& key,
                                                              Json const& value) {
    auto bucket = mod_bucket_(key);
    if (!bucket)
        return std::unexpected(std::move(bucket.error()));
    auto& [id, entries] = *bucket;
    if (value.is_null()) {
        if (!entries.contains(key))
            return {};
        entries.erase(key);
        if (entries.empty()) {
            if (auto erased = db_.erase(id); !erased)
                return std::unexpected(invalidate_(std::move(erased.error()), "Deleting mod data"));
            return {};
        }
    } else {
        entries[key] = value;
    }
    ByteArray raw;
    DataStreamFunctions writer({},
                               [&](std::span<char const> bytes)
                                   -> std::expected<std::size_t, StarException> {
                                   if (bytes.size() > MOD_BUCKET_BYTES - raw.size())
                                       return std::unexpected(WorldStorageException(
                                           "Mod data bucket exceeds 8 MiB; split into pages"));
                                   raw.append(bytes);
                                   return bytes.size();
                               });
    if (auto written = writer.write(Json(std::move(entries))); !written)
        return std::unexpected(std::move(written.error()));
    auto compressed = compress(raw.span());
    if (!compressed)
        return std::unexpected(std::move(compressed.error()));
    if (auto stored = db_.insert(id, *compressed); !stored)
        return std::unexpected(invalidate_(std::move(stored.error()), "Writing mod data"));
    return {};
}

std::expected<void, StarException> WorldStorage::set_world_metadata(VersionedJson const& metadata) {
    if (auto drained = await_save_(); !drained)
        return std::unexpected(
            invalidate_(std::move(drained.error()), "Autosave before metadata write"));
    saves_->nextMetadata.reset();
    auto metadataRecordKey = metadata_key_();
    if (!metadataRecordKey)
        return std::unexpected(std::move(metadataRecordKey.error()));
    auto serializedMetadata =
        write_world_metadata_({.worldSize = Vec2U(tileArray_->size()), .userMetadata = metadata});
    if (!serializedMetadata)
        return std::unexpected(std::move(serializedMetadata.error()));
    saves_->forget(*metadataRecordKey);
    return write_changed_(StoreType::Metadata, *metadataRecordKey, *serializedMetadata);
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
            return !generatorFacade_->population_pending(sector);
    }
    return false;
}

// Recursive neighbor loads and entity callbacks belong to the same operation.
// Neither the factory nor the tile catalogs are needed for every operation.
struct WorldStorage::SectorResources {
    ContentSnapshot const& content;
    std::shared_ptr<EntityFactory const> factory{};
    std::optional<ResourceSnapshot<MaterialDatabase, LiquidsDatabase>> tiles{};

    [[nodiscard]] std::expected<void, StarException> load_factory() {
        if (!factory) {
            auto loaded = content.get<EntityFactory>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            factory = std::move(*loaded);
        }
        return {};
    }
};

// A speculative failure is a miss. Only a demand read can invalidate the
// world. The terminal receiver owns this particular request through both hops.
Task<void> WorldStorage::PrefetchState::Pipeline::load(Request& request, BTreeDatabase& database,
                                                       ByteArray key, ContentSnapshot snapshot) {
    auto bytes =
        co_await schedule<std::optional<ByteArray>>(reads,
                                                    [&](std::stop_token)
                                                        -> TaskResult<std::optional<ByteArray>> {
                                                        if (!request.claim(Request::Read::Issued))
                                                            return std::nullopt;
                                                        auto found = database.find(key);
                                                        if (!found || !*found ||
                                                            (**found).size() >
                                                                SLOT_BYTES - sizeof(TileArray))
                                                            return std::nullopt;
                                                        return std::move(*found);
                                                    });
    if (!bytes)
        co_return std::unexpected(std::move(bytes.error()));
    if (!*bytes)
        co_return TaskResult<void>{};

    // No database lock or thread-local content binding crosses suspension.
    // All referenced inputs live in the frame until this task completes.
    co_return co_await schedule<void>(decodes, [&](std::stop_token stop) -> TaskResult<void> {
        auto binding = snapshot.bind();
        SectorResources resources{binding.snapshot()};
        auto start = std::chrono::steady_clock::now();
        auto decoded = read_tile_sector_(resources, **bytes);
        request.decodeTime = std::chrono::steady_clock::now() - start;
        if (stop.stop_requested())
            return std::unexpected(TaskStopped{});
        if (decoded)
            request.tiles = std::move(*decoded);
        return {};
    });
}

std::expected<void, StarException> WorldStorage::prefetch_sector_(Sector sector) {
    auto& state = *prefetch_;
    auto& pressure = services_.execution.world_budget();
    if (state.closed || saves_->active || pressure.storage_pressure())
        return {};
    auto slot = state.slots.end();
    for (auto it = state.slots.begin(); it != state.slots.end(); ++it) {
        auto& request = *it;
        if (request && request->stop.stop_requested() &&
            request->done.load(std::memory_order_acquire))
            request.reset();
        if (!request)
            slot = it;
        else if (request->sector == sector)
            return {};
    }
    // A hint must not force a synchronous flush of unrelated writes.
    if (slot == state.slots.end() || !pendingTileSaves_.empty())
        return {};
    if (!state.pipeline) {
        auto disk = services_.execution.scheduler(ExecutionDomain::Io);
        if (!disk || disk->is_current())
            return {};
        auto cpu = services_.execution.scheduler();
        if (!cpu || cpu->is_current())
            return {};
        state.pipeline.emplace(*disk, *cpu);
    }
    auto key = tile_sector_key_(sector);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto snapshot = services_.content.capture();
    auto request =
        std::make_shared<PrefetchState::Request>(pressure, sector, snapshot.publication());
    state.pipeline->load(*request, db_, std::move(*key), std::move(snapshot))
        .start([request](
                   TaskResult<void>) { request->done.store(true, std::memory_order_release); },
               request->stop.get_token());
    *slot = std::move(request);
    return {};
}

void WorldStorage::cancel_prefetch_(Sector sector) {
    for (auto& request : prefetch_->slots) {
        if (request && request->sector == sector) {
            request->retire();
            if (request->done.load(std::memory_order_acquire))
                request.reset();
            return;
        }
    }
}

std::expected<void, StarException> WorldStorage::drain_prefetches_() {
    auto& state = *prefetch_;
    state.closed = true;
    if (!state.pipeline)
        return {};
    for (auto& slot : state.slots)
        if (slot)
            slot->retire();
    // A read completion can submit its decode. Close admission on both
    // sides, then drain the producers before retiring their destination.
    state.pipeline->decodes.request_stop();
    if (auto reads = state.pipeline->reads.stop_and_join(); !reads)
        return reads;
    if (auto decodes = state.pipeline->decodes.join(); !decodes)
        return decodes;
    state.pipeline.reset();
    state.slots = {};
    return {};
}

std::optional<WorldStorage::TileSectorStore>
WorldStorage::take_prefetched_tile_sector_(Sector sector, std::uint64_t publication) {
    for (auto& slot : prefetch_->slots) {
        if (!slot || slot->sector != sector)
            continue;
        // Never wait behind unrelated work on either pool. Demand
        // falls through to the authoritative owner read, including errors.
        if (slot->publication != publication || slot->phase() != PrefetchState::Phase::Ready) {
            using Read = PrefetchState::Request::Read;
            if (slot->read.exchange(Read::Superseded) == Read::Issued)
                performance::counter(performance::Metric::PrefetchDuplicate, 1);
            prefetch_->observe(false);
            cancel_prefetch_(sector);
            return {};
        }
        auto request = std::exchange(slot, {});
        bool hit = request->tiles.has_value();
        prefetch_->observe(hit, request->decodeTime);
        if (!hit && request->read.load() == PrefetchState::Request::Read::Issued)
            performance::counter(performance::Metric::PrefetchDuplicate, 1);
        return std::move(request->tiles);
    }
    return {};
}

std::expected<void, StarException> WorldStorage::load_sector(Sector sector) {
    auto binding = services_.content.pin();
    SectorResources resources{binding.snapshot()};
    auto result = [&]() -> std::expected<void, StarException> {
        {
            auto operationResult1 =
                load_sector_to_level_(resources, sector, SectorLoadLevel::Loaded);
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
    auto binding = services_.content.pin();
    SectorResources resources{binding.snapshot()};
    auto result = [&]() -> std::expected<void, StarException> {
        {
            auto operationResult1 =
                generate_sector_to_level_(resources, sector, SectorGenerationLevel::Complete);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
            if (operationResult1->first && generatorFacade_->population_pending(sector))
                if (auto populated = generatorFacade_->populate_sector(sector); !populated)
                    return populated;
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

std::expected<void, StarException> WorldStorage::queue_sector_activation(Sector sector,
                                                                         bool background) {
    if (!tileArray_->sector_valid(sector))
        return {};
    if (auto p = sectorMetadata_.find_ref(sector)) {
        auto ptimeToLiveResult1 = randomized_sector_ttl_();
        if (!ptimeToLiveResult1)
            return std::unexpected(std::move(ptimeToLiveResult1.error()));
        p->get().timeToLive = std::move((*ptimeToLiveResult1));
        // A partially populated save has complete terrain. A synchronous
        // generate_queue must still see its outstanding activation request.
        if (p->get().loadLevel == SectorLoadLevel::Loaded &&
            p->get().generationLevel == SectorGenerationLevel::Complete &&
            !generatorFacade_->population_pending(sector))
            return {};
    }

    auto p = generationQueue_.insert(sector, GenerationQueueEntry{generationQueueTimeToLive_});
    if (!background)
        generationQueue_.move_to_front(p.first);
    return {};
}

std::expected<void, StarException> WorldStorage::trigger_terraform_sector(Sector sector) {
    auto binding = services_.content.pin();
    SectorResources resources{binding.snapshot()};
    auto result = [&]() -> std::expected<void, StarException> {
        {
            auto operationResult1 =
                load_sector_to_level_(resources, sector, SectorLoadLevel::Loaded);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        if (auto p = sectorMetadata_.find_ref(sector)) {
            if (p->get().generationLevel < SectorGenerationLevel::Complete) {
                auto operationResult1 =
                    generate_sector_to_level_(resources, sector, SectorGenerationLevel::Complete);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }

            if (generatorFacade_->population_pending(sector))
                if (auto populated = generatorFacade_->populate_sector(sector); !populated)
                    return populated;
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

std::expected<void, StarException> WorldStorage::generate_queue(
    std::optional<std::size_t> sectorGenerationLevelLimit,
    std::function<GenerationPriorityPositions()> const& collectPriorityPositions,
    std::function<GenerationPriorityPositions()> const& collectPredictions, bool deferPopulation) {
    auto binding = services_.content.pin();
    SectorResources resources{binding.snapshot()};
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

        // Pre-read only requested sectors. Predictions can change IO priority,
        // never generation order, TTL, or the number of levels committed.
        if (!generationQueue_.empty() && sectorGenerationLevelLimit.value_or(npos) != 0) {
            auto predictions = generationQueue_.size() > 1 && collectPredictions
                                   ? collectPredictions()
                                   : GenerationPriorityPositions{};
            WorldGeometry geometry(tileArray_->size());
            auto capacity = services_.execution.world_budget().storage_pressure()
                                ? 0
                                : prefetch_->allowance((tileArray_->loaded_sector_count() +
                                                        pendingTileSaves_.size()) *
                                                               sizeof(TileArray) +
                                                           saves_->cachedBytes + saves_->batchBytes,
                                                       !predictions.empty());
            auto immediate = predictions.empty() ? capacity : std::min<std::size_t>(2, capacity);
            std::array<Sector, PrefetchState::CAPACITY> plan;
            std::array<float, PrefetchState::CAPACITY> scores;
            std::size_t count = 0;
            for (auto const& [sector, entry] : generationQueue_) {
                if (!capacity)
                    break;
                if (sector_load_level(sector) != SectorLoadLevel::None)
                    continue;
                if (count < immediate) {
                    plan[count++] = sector;
                    continue;
                }
                if (predictions.empty())
                    break;
                auto center = RectF(tileArray_->sector_region(sector)).center();
                float distance = std::numeric_limits<float>::max();
                for (auto const& prediction : predictions)
                    distance = std::min(distance, vmag_squared(geometry.diff(center, prediction)));
                // Stable top-k, with no allocation or change to generation order.
                auto index = count;
                while (index > immediate && distance < scores[index - 1]) {
                    if (index < capacity) {
                        scores[index] = scores[index - 1];
                        plan[index] = plan[index - 1];
                    }
                    --index;
                }
                if (index < capacity) {
                    scores[index] = distance;
                    plan[index] = sector;
                    count = std::min(count + 1, capacity);
                }
            }
            auto wanted = std::span(plan).first(count);
            prefetch_->reconcile(wanted, resources.content.publication());
            for (auto sector : wanted)
                if (auto read = prefetch_sector_(sector); !read)
                    return read;
        }

        while (!generationQueue_.empty()) {
            if (sectorGenerationLevelLimit && *sectorGenerationLevelLimit == 0)
                break;

            auto first = generationQueue_.first_key();
            if (!first)
                return std::unexpected(std::move(first.error()));
            // Generation callbacks can reorder the queue.
            auto sector = first->get();
            auto autopResult1 =
                generate_sector_to_level_(resources, sector, SectorGenerationLevel::Complete,
                                          sectorGenerationLevelLimit.value_or(npos));
            if (!autopResult1)
                return std::unexpected(std::move(autopResult1.error()));
            auto p = std::move((*autopResult1));

            if (p.first) {
                if (!deferPopulation && generatorFacade_->population_pending(sector))
                    if (auto populated = generatorFacade_->populate_sector(sector); !populated)
                        return populated;
                generationQueue_.remove(sector);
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
    auto binding = services_.content.pin();
    SectorResources resources{binding.snapshot()};
    auto result = [&]() -> std::expected<void, StarException> {
        // Tick down generation queue entries, and erase any that are expired.
        Star::erase_if(generationQueue_, [this, dt](auto& p) {
            p.second.timeToLive -= dt;
            if (p.second.timeToLive > 0.0f)
                return false;
            cancel_prefetch_(p.first);
            return true;
        });

        auto& pressure = services_.execution.world_budget();
        if (!saves_->active && saves_->cachedBytes && pressure.memory_pressure())
            saves_->clear_cache();
        auto resident = tileArray_->loaded_sector_count() * sizeof(TileArray);
        auto pending =
            pendingTileSaves_.size() * sizeof(TileArray) + saves_->batchBytes + saves_->cachedBytes;
        if (generationQueue_.empty() || resident + pending >= prefetch_->residentBudget ||
            pressure.storage_pressure())
            prefetch_->reconcile({}, resources.content.publication());
        if (performance::ENABLED) {
            using M = performance::Metric;
            performance::counter(M::ResidentTileBytes, resident);
            performance::counter(M::PendingTileSaveBytes, pending);
            performance::counter(M::ResidentEntities, entityMap_->size());
            performance::counter(M::PrefetchReservedBytes,
                                 std::ranges::count_if(prefetch_->slots, [](auto const& slot) {
                                     return bool(slot);
                                 }) * PrefetchState::SLOT_BYTES);
        }
        // Unloads and entity callbacks may change later sectors. Keep this tick's
        // post-decrement metadata, but only for sectors that need inspection.
        auto candidates = std::move(tickCandidates_);
        auto recycle = make_scope_exit([&] {
            candidates.clear();
            tickCandidates_ = std::move(candidates);
        });
        for (auto& [sector, metadata] : sectorMetadata_) {
            metadata.timeToLive -= dt;
            if (metadata.timeToLive <= 0.0f || metadata.loadLevel != SectorLoadLevel::Entities)
                candidates.emplace_back(sector, metadata);
        }
        auto sectorLess = [](Sector const& a, Sector const& b) {
            if (a[0] != b[0])
                return a[0] < b[0];
            return a[1] < b[1];
        };
        candidates.sort([&](auto const& a, auto const& b) { return sectorLess(a.first, b.first); });
        if (auto loaded = resources.load_factory(); !loaded)
            return std::unexpected(std::move(loaded.error()));
        unsigned unloaded = 0, skipped = 0;
        for (auto const& [sector, metadata] : candidates) {
            bool const needsUnload = metadata.timeToLive <= 0.0f;

            bool keepAlive = false;
            List<EntityHandle> zombieEntities;
            auto inspect =
                [&](EntityHandle handle,
                    std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                if (!belongs_in_sector_(sector, entity->position()))
                    return {};
                if (!keepAlive) {
                    auto active = generatorFacade_->entity_keep_alive(*this, entity);
                    if (!active)
                        return std::unexpected(std::move(active.error()));
                    if (*active) {
                        keepAlive = true;
                        return {};
                    }
                }
                if (metadata.loadLevel < SectorLoadLevel::Entities)
                    zombieEntities.push_back(handle);
                return {};
            };
            // The synchronous scan borrows the closure, including for empty
            // sectors. Owning its captures allocates once per candidate.
            auto scanned = entityMap_->for_each_live_in(RectF(tileArray_->sector_region(sector)),
                                                        std::ref(inspect));
            if (!scanned)
                return std::unexpected(std::move(scanned.error()));

            if (keepAlive) {
                auto autottlResult1 = randomized_sector_ttl_();
                if (!autottlResult1)
                    return std::unexpected(std::move(autottlResult1.error()));
                auto ttl = std::move((*autottlResult1));
                set_sector_time_to_live(sector, ttl);
            } else if (needsUnload) {
                auto autodidUnloadResult1 =
                    unload_sector_to_level_(resources, sector, SectorLoadLevel::None);
                if (!autodidUnloadResult1)
                    return std::unexpected(std::move(autodidUnloadResult1.error()));
                auto didUnload = std::move((*autodidUnloadResult1));
                (didUnload ? unloaded : skipped)++;
            } else if (!zombieEntities.empty()) {
                List<EntityHandle> zombiesToStore;
                List<EntityHandle> zombiesToRemove;
                for (auto handle : zombieEntities) {
                    auto entity = entityMap_->resolve(handle);
                    if (!entity)
                        continue;
                    auto persistent = generatorFacade_->entity_persistent(*this, entity);
                    if (!persistent)
                        return std::unexpected(std::move(persistent.error()));
                    (*persistent ? zombiesToStore : zombiesToRemove).push_back(handle);
                }

                for (auto handle : zombiesToRemove) {
                    auto entity = entityMap_->remove_entity(handle);
                    if (!entity)
                        continue;
                    if (auto retired = generatorFacade_->destruct_entity(*this, entity); !retired)
                        return retired;
                }

                if (!zombiesToStore.empty()) {
                    if (auto drained = await_save_(); !drained)
                        return std::unexpected(std::move(drained.error()));
                    EntitySectorStore sectorStore;
                    auto autofoundResult1 = entity_sector_key_(sector);
                    if (!autofoundResult1)
                        return std::unexpected(std::move(autofoundResult1.error()));
                    saves_->forget(*autofoundResult1);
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
                    for (auto handle : zombiesToStore) {
                        auto entity = entityMap_->remove_entity(handle);
                        if (!entity)
                            continue;
                        if (auto retired = generatorFacade_->destruct_entity(*this, entity);
                            !retired)
                            return retired;
                        if (auto uniqueId = entity->unique_id()) {
                            auto added = storedUniques.add(*uniqueId, {sector, entity->position()});
                            if (!added)
                                return std::unexpected(std::move(added.error()));
                        }
                        auto stored = resources.factory->store_versioned_entity(entity);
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
                            write_changed_(StoreType::EntitySector, *operationResult1,
                                           *operationResult2);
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
            services_.logMap.set(Star::format("server_{}_storage", worldId->get()),
                                 Star::format("{} active, {}/{} unloaded ({} held)",
                                              sectorMetadata_.size(), unloaded, skipped + unloaded,
                                              skipped));
        }
        return {};
    }();
    if (!result)
        return std::unexpected(
            invalidate_(std::move(result.error()), "WorldStorage exception during tick"));
    return result;
}

std::expected<void, StarException> WorldStorage::unload_all(bool force) {
    if (saves_->failure)
        return std::unexpected(*saves_->failure);
    auto binding = services_.content.pin();
    SectorResources resources{binding.snapshot()};
    auto result = [&]() -> std::expected<void, StarException> {
        auto autostorageConfigResult1 = resources.content.get<Assets>();
        if (!autostorageConfigResult1)
            return std::unexpected(std::move(autostorageConfigResult1.error()));
        auto autostorageConfigResult2 = (*autostorageConfigResult1)->json("/worldstorage.config");
        if (!autostorageConfigResult2)
            return std::unexpected(std::move(autostorageConfigResult2.error()));
        auto storageConfig = std::move((*autostorageConfigResult2));
        auto sectors = sectorMetadata_.keys();
        sectors.sort([](Sector const& a, Sector const& b) {
            if (a[0] != b[0])
                return a[0] < b[0];
            return a[1] < b[1];
        });

        // Entities can do some strange things during unload, such as repeatedly
        // creating new entities during uninit, or setting their bounding box null
        // or being entirely outside of the world geometry.  This limits the number
        // of tries to completely uninit and store all entities before giving up
        // and just letting some entities not be stored.
        if (entityMap_) {
            auto unsignedforceUnloadTriesResult1 =
                storageConfig.get<std::uint64_t>("forceUnloadTries");
            if (!unsignedforceUnloadTriesResult1)
                return std::unexpected(std::move(unsignedforceUnloadTriesResult1.error()));
            unsigned forceUnloadTries = std::move((*unsignedforceUnloadTriesResult1));
            for (unsigned i = 0; i < forceUnloadTries; ++i) {
                for (auto& sector : sectors) {
                    auto operationResult1 =
                        unload_sector_to_level_(resources, sector, SectorLoadLevel::Tiles, force);
                    if (!operationResult1)
                        return std::unexpected(std::move(operationResult1.error()));
                }

                if (!force || entityMap_->size() == 0)
                    break;
            }
        }
        for (auto& sector : sectors) {
            auto operationResult1 =
                unload_sector_to_level_(resources, sector, SectorLoadLevel::None, force);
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

std::expected<void, StarException> WorldStorage::await_save_() {
    if (saves_->failure)
        return std::unexpected(*saves_->failure);
    if (!saves_->active)
        return {};
    performance::Span wait(performance::Metric::SaveWait);
    if (auto result = saves_->active->get(); !result)
        return result;
    saves_->active.reset();
    saves_->acknowledge();
    return {};
}

std::expected<void, StarException>
WorldStorage::request_save(std::optional<VersionedJson> metadata) {
    if (saves_->active) {
        saves_->again = true;
        if (metadata)
            saves_->nextMetadata = std::move(metadata);
        performance::counter(performance::Metric::SaveCoalesced, 1);
        return {};
    }
    if (auto saved = sync_sectors_(true, std::move(metadata)); !saved)
        return std::unexpected(invalidate_(std::move(saved.error()), "WorldStorage autosave"));
    return {};
}

std::expected<bool, StarException> WorldStorage::poll_save() {
    if (saves_->active && !saves_->active->done())
        return false;
    if (auto result = await_save_(); !result)
        return std::unexpected(invalidate_(std::move(result.error()), "WorldStorage autosave"));
    if (!saves_->again)
        return true;
    if (auto saved = request_save(std::nullopt); !saved)
        return std::unexpected(std::move(saved.error()));
    return false;
}

std::expected<void, StarException>
WorldStorage::write_changed_(StoreType type, ByteArray const& key, ByteArray const& data) {
    performance::counter(performance::Metric::SaveEncodedBytes, data.size());
    auto previous = db_.find(key);
    if (!previous)
        return std::unexpected(std::move(previous.error()));
    if (*previous && **previous == data) {
        performance::counter(SaveState::clean_metric(type), 1);
        return {};
    }
    if (auto written = db_.insert(key, data); !written)
        return std::unexpected(std::move(written.error()));
    performance::counter(performance::Metric::SaveInsertedBytes, data.size());
    return {};
}

std::expected<void, StarException>
WorldStorage::sync_sectors_(bool background, std::optional<VersionedJson> metadata) {
    if (auto drained = await_save_(); !drained)
        return drained;
    if (auto flushed = flush_pending_saves_(); !flushed)
        return flushed;
    auto& state = *saves_;
    ++state.revision;
    state.again = false;
    if (!metadata)
        metadata = std::move(state.nextMetadata);
    state.nextMetadata.reset();
    auto capture = [&]() -> std::expected<void, StarException> {
        performance::Span span(performance::Metric::SaveCapture);
        auto binding = services_.content.pin();
        SectorResources resources{binding.snapshot()};
        if (metadata) {
            auto key = metadata_key_();
            if (!key)
                return std::unexpected(std::move(key.error()));
            auto raw = serialize_metadata_({Vec2U(tileArray_->size()), std::move(*metadata)});
            if (!raw)
                return std::unexpected(std::move(raw.error()));
            state.capture_raw(StoreType::Metadata, std::move(*key), std::move(*raw));
        }
        // Additions change the size; a removal or replay restore can replace
        // keys without changing the count between two captures.
        if (state.orderInvalidated || state.orderedSectors.size() != sectorMetadata_.size()) {
            state.orderedSectors = sectorMetadata_.keys();
            state.orderedSectors.sort([](Sector const& a, Sector const& b) {
                return a[0] != b[0] ? a[0] < b[0] : a[1] < b[1];
            });
            state.orderInvalidated = false;
        }
        for (auto const& sector : state.orderedSectors) {
            if (state.batchBytes >= state.budget) {
                performance::counter(performance::Metric::SaveSpill, 1);
                if (auto staged = state.submit(*this, false); !staged)
                    return staged;
                if (auto drained = await_save_(); !drained)
                    return drained;
            }
            if (auto synced = sync_sector_(resources, sector); !synced)
                return synced;
        }
        return {};
    };
    if (auto captured = capture(); !captured)
        return captured;
    if (state.records.empty() && !background) {
        state.report_skipped();
        return {};
    }
    if (auto submitted = state.submit(*this, background); !submitted)
        return submitted;
    return background ? std::expected<void, StarException>{} : await_save_();
}

std::expected<void, StarException> WorldStorage::flush_pending_saves_() {
    // FIFO is the version order. A later snapshot of the same sector can
    // only replace an earlier one, never the reverse. Keep writes uncommitted
    // until every encoder, entity store and index update has succeeded.
    while (!pendingTileSaves_.empty()) {
        auto& pending = pendingTileSaves_.front();
        auto encoded = pending.encoded.get();
        if (!encoded)
            return std::unexpected(
                std::move(encoded.error())
                    .with_context(Star::format("Failed to save tile sector {}", pending.sector)));
        saves_->forget(pending.key);
        if (auto stored = write_changed_(StoreType::TileSector, pending.key, encoded->get());
            !stored)
            return stored;
        pendingTileSaves_.pop_front();
        tileMemory_.resize((tileArray_->loaded_sector_count() + pendingTileSaves_.size()) *
                           sizeof(TileArray));
    }
    return {};
}

void WorldStorage::discard_pending_saves_() {
    if (saves_->active) {
        (void)saves_->active->get();
        saves_->active.reset();
    }
    saves_->records.clear();
    saves_->encodedMemory.resize(0);
    saves_->batchBytes = 0;
    saves_->clear_cache();
    saves_->nextMetadata.reset();
    saves_->again = false;
    if (saves_->io) {
        (void)saves_->io->join();
        saves_->io.reset();
    }
    pendingTileSaves_.clear();
    if (saveScope_) {
        (void)saveScope_->stop_and_join();
        saveScope_.reset();
    }
    if (tileArray_)
        tileMemory_.resize(tileArray_->loaded_sector_count() * sizeof(TileArray));
}

std::expected<void, StarException> WorldStorage::sync() {
    auto result = sync_sectors_(false, std::nullopt);
    if (result) {
        performance::Span span(performance::Metric::SaveCommit);
        result = db_.commit();
    }
    if (!result)
        return std::unexpected(
            invalidate_(std::move(result.error()), "WorldStorage exception during sync"));
    return result;
}

std::expected<WorldChunks, StarException> WorldStorage::read_chunks() {
    auto result = [&]() -> std::expected<WorldChunks, StarException> {
        // Export stages a complete view but does not commit. A previously
        // coalesced periodic request still owes the caller a durable save.
        bool again = saves_->again;
        auto synced = sync_sectors_(false, std::nullopt);
        if (!synced)
            return std::unexpected(std::move(synced.error()));
        saves_->again = again;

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

std::expected<ByteArray, StarException> WorldStorage::capture_replay_state() const {
    DataStreamBuffer ds;
    auto writeSector = [&](Sector const& sector) -> std::expected<void, StarException> {
        if (!std::in_range<std::uint32_t>(sector[0]) || !std::in_range<std::uint32_t>(sector[1]))
            return std::unexpected(
                WorldStorageException("Sector coordinates exceed replay checkpoint range"));
        if (auto written = ds.write(static_cast<std::uint32_t>(sector[0])); !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = ds.write(static_cast<std::uint32_t>(sector[1])); !written)
            return std::unexpected(std::move(written.error()));
        return {};
    };
    auto metadata = sectorMetadata_.pairs();
    std::sort(metadata.begin(), metadata.end(),
              [](auto const& a, auto const& b) { return a.first < b.first; });
    if (auto written = ds.write_vlq_u(metadata.size()); !written)
        return std::unexpected(std::move(written.error()));
    for (auto const& [sector, entry] : metadata) {
        if (auto written = writeSector(sector); !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = ds.write(static_cast<std::uint8_t>(entry.loadLevel)); !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = ds.write(static_cast<std::uint8_t>(entry.generationLevel)); !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = ds.write(entry.timeToLive); !written)
            return std::unexpected(std::move(written.error()));
    }
    auto queues = generationQueue_.pairs();
    if (auto written = ds.write_vlq_u(queues.size()); !written)
        return std::unexpected(std::move(written.error()));
    for (auto const& [sector, entry] : queues) {
        if (auto written = writeSector(sector); !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = ds.write(entry.timeToLive); !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = ds.write(entry.sortKey); !written)
            return std::unexpected(std::move(written.error()));
    }
    if (auto written = ds.write(floatingDungeonWorld_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(sectorTimeToLive_[0]); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(sectorTimeToLive_[1]); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(generationQueueTimeToLive_); !written)
        return std::unexpected(std::move(written.error()));
    return ds.take_data();
}

std::expected<void, StarException> WorldStorage::restore_replay_state(ByteArray const& state) {
    DataStreamBuffer ds(state);
    auto remaining = [&]() -> std::size_t {
        auto position = ds.pos();
        if (!position || *position > ds.size())
            return 0;
        return ds.size() - *position;
    };
    auto readSector = [&]() -> std::expected<Sector, StarException> {
        std::uint32_t x = 0, y = 0;
        if (auto read = ds.read(x); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = ds.read(y); !read)
            return std::unexpected(std::move(read.error()));
        return Sector{static_cast<std::size_t>(x), static_cast<std::size_t>(y)};
    };
    std::uint64_t metadataCount = 0;
    if (auto read = ds.read_vlq_u(metadataCount); !read)
        return std::unexpected(std::move(read.error()));
    if (metadataCount > remaining() / (sizeof(std::uint32_t) * 2 + 6))
        return std::unexpected(WorldStorageException("Replay storage metadata is malformed"));
    StableHashMap<Sector, SectorMetadata> metadata;
    for (std::uint64_t i = 0; i < metadataCount; ++i) {
        auto sector = readSector();
        if (!sector)
            return std::unexpected(std::move(sector.error()));
        if (!tileArray_->sector_valid(*sector))
            return std::unexpected(
                WorldStorageException("Replay storage metadata names an invalid sector"));
        std::uint8_t loadLevel = 0, generationLevel = 0;
        if (auto read = ds.read(loadLevel); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = ds.read(generationLevel); !read)
            return std::unexpected(std::move(read.error()));
        if (loadLevel > static_cast<std::uint8_t>(SectorLoadLevel::Loaded) ||
            generationLevel > static_cast<std::uint8_t>(SectorGenerationLevel::Terraform))
            return std::unexpected(
                WorldStorageException("Replay storage metadata has an invalid sector level"));
        SectorMetadata entry;
        entry.loadLevel = static_cast<SectorLoadLevel>(loadLevel);
        entry.generationLevel = static_cast<SectorGenerationLevel>(generationLevel);
        if (auto read = ds.read(entry.timeToLive); !read)
            return std::unexpected(std::move(read.error()));
        auto inserted = metadata.insert(*sector, entry);
        if (!inserted.second)
            return std::unexpected(
                WorldStorageException("Replay storage metadata has a duplicate sector"));
    }
    std::uint64_t queueCount = 0;
    if (auto read = ds.read_vlq_u(queueCount); !read)
        return std::unexpected(std::move(read.error()));
    if (queueCount > remaining() / (sizeof(std::uint32_t) * 2 + 8))
        return std::unexpected(WorldStorageException("Replay generation queue is malformed"));
    OrderedHashMap<Sector, GenerationQueueEntry> queue;
    for (std::uint64_t i = 0; i < queueCount; ++i) {
        auto sector = readSector();
        if (!sector)
            return std::unexpected(std::move(sector.error()));
        if (!tileArray_->sector_valid(*sector))
            return std::unexpected(
                WorldStorageException("Replay generation queue names an invalid sector"));
        GenerationQueueEntry entry;
        if (auto read = ds.read(entry.timeToLive); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = ds.read(entry.sortKey); !read)
            return std::unexpected(std::move(read.error()));
        auto inserted = queue.insert(*sector, entry);
        if (!inserted.second)
            return std::unexpected(
                WorldStorageException("Replay generation queue has a duplicate sector"));
    }
    bool floatingDungeon = false;
    if (auto read = ds.read(floatingDungeon); !read)
        return std::unexpected(std::move(read.error()));
    Vec2F sectorTtl;
    if (auto read = ds.read(sectorTtl[0]); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = ds.read(sectorTtl[1]); !read)
        return std::unexpected(std::move(read.error()));
    float queueTtl = 0.0f;
    if (auto read = ds.read(queueTtl); !read)
        return std::unexpected(std::move(read.error()));
    auto ended = ds.at_end();
    if (!ended)
        return std::unexpected(std::move(ended.error()));
    if (!*ended)
        return std::unexpected(WorldStorageException("Replay storage state has trailing bytes"));
    prefetch_->reconcile({}, services_.content.capture().publication());
    sectorMetadata_ = std::move(metadata);
    saves_->orderInvalidated = true;
    generationQueue_ = std::move(queue);
    floatingDungeonWorld_ = floatingDungeon;
    sectorTimeToLive_ = sectorTtl;
    generationQueueTimeToLive_ = queueTtl;
    return {};
}

std::expected<void, StarException> WorldStorage::restore_replay_sectors(List<Sector> const& sectors,
                                                                        ByteArray const& state) {
    auto current = tileArray_->loaded_sectors();
    auto target = sectors;
    auto less = [](Sector const& a, Sector const& b) {
        if (a[0] != b[0])
            return a[0] < b[0];
        return a[1] < b[1];
    };
    current.sort(less);
    target.sort(less);
    bool same = current.size() == target.size();
    for (std::size_t i = 0; same && i < current.size(); ++i)
        same = current[i] == target[i];
    if (!same) {
        for (auto const& sector : target) {
            if (!tileArray_->sector_valid(sector))
                return std::unexpected(
                    WorldStorageException("Replay loaded-sector list names an invalid sector"));
        }
        if (auto unloaded = unload_all(true); !unloaded)
            return unloaded;
        for (auto const& sector : target) {
            if (auto loaded = load_sector(sector); !loaded)
                return loaded;
        }
    }
    return restore_replay_state(state);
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
    auto bytes = serialize_metadata_(metadata);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    return compress(*bytes);
}

std::expected<ByteArray, StarException>
WorldStorage::serialize_metadata_(WorldMetadataStore const& metadata) {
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
    return ds.take_data();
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
    auto bytes = serialize_entities_(store);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    return compress(*bytes);
}

std::expected<ByteArray, StarException>
WorldStorage::serialize_entities_(EntitySectorStore const& store) {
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
    return ds.take_data();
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
WorldStorage::read_tile_sector_(SectorResources& resources, ByteArray const& data) {
    performance::Span decode(performance::Metric::SectorDecode);
    // Validate both ID spaces and their replacements against one publication.
    if (!resources.tiles) {
        auto loaded = resources.content.snapshot<MaterialDatabase, LiquidsDatabase>();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        resources.tiles.emplace(std::move(*loaded));
    }
    auto const& matDatabase = resources.tiles->get<MaterialDatabase>().get();
    auto const& liquidsDatabase = resources.tiles->get<LiquidsDatabase>().get();
    auto config = resources.tiles->assets().json("/worldstorage.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& storageConfig = *config;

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

    store.tiles = std::make_unique<TileArray>();
    for (std::size_t y = 0; y < WORLD_SECTOR_SIZE; ++y) {
        for (std::size_t x = 0; x < WORLD_SECTOR_SIZE; ++x) {
            auto& tile = (*store.tiles)(x, y);
            if (auto read = tile.read(ds, store.tileSerializationVersion); !read)
                return std::unexpected(std::move(read.error()));

            if (!matDatabase.is_valid_material_id(tile.foreground)) {
                auto tileforegroundResult1 =
                    storageConfig.get<std::uint64_t>("replacementMaterialId");
                if (!tileforegroundResult1)
                    return std::unexpected(std::move(tileforegroundResult1.error()));
                tile.foreground = std::move((*tileforegroundResult1));
            }
            if (!matDatabase.is_valid_material_id(tile.background)) {
                auto tilebackgroundResult1 =
                    storageConfig.get<std::uint64_t>("replacementMaterialId");
                if (!tilebackgroundResult1)
                    return std::unexpected(std::move(tilebackgroundResult1.error()));
                tile.background = std::move((*tilebackgroundResult1));
            }
            if (!matDatabase.is_valid_mod_id(tile.foregroundMod)) {
                auto tileforegroundModResult1 =
                    storageConfig.get<std::uint64_t>("replacementModId");
                if (!tileforegroundModResult1)
                    return std::unexpected(std::move(tileforegroundModResult1.error()));
                tile.foregroundMod = std::move((*tileforegroundModResult1));
            }
            if (!matDatabase.is_valid_mod_id(tile.backgroundMod)) {
                auto tilebackgroundModResult1 =
                    storageConfig.get<std::uint64_t>("replacementModId");
                if (!tilebackgroundModResult1)
                    return std::unexpected(std::move(tilebackgroundModResult1.error()));
                tile.backgroundMod = std::move((*tilebackgroundModResult1));
            }
            if (!liquidsDatabase.is_valid_liquid_id(tile.liquid.liquid)) {
                auto replacementLiquidId = storageConfig.get<std::uint64_t>("replacementLiquidId");
                if (!replacementLiquidId)
                    return std::unexpected(std::move(replacementLiquidId.error()));
                LiquidId replacementLiquid = std::move((*replacementLiquidId));
                if (replacementLiquid == EMPTY_LIQUID_ID)
                    tile.liquid = LiquidStore();
                else
                    tile.liquid.liquid = replacementLiquid;
            }
        }
    }

    return store;
}

std::expected<void, StarException>
WorldStorage::store_tile_sector_(Sector const& sector, SectorGenerationLevel generationLevel,
                                 std::unique_ptr<TileArray> tiles) {
    performance::Span span(performance::Metric::Save);
    if (!tiles)
        return std::unexpected(
            StarException(WorldStorageException("Cannot store an unloaded tile sector")));
    auto key = tile_sector_key_(sector);
    if (!key)
        return std::unexpected(std::move(key.error()));

    // Bound retained snapshots while still letting the executor compress a
    // group of sectors in parallel.
    constexpr std::size_t MAX_PENDING_TILE_SAVES = 8;
    auto limit = services_.execution.world_budget().storage_pressure() ? 1 : MAX_PENDING_TILE_SAVES;
    if (pendingTileSaves_.size() >= limit ||
        (!pendingTileSaves_.empty() &&
         (tileArray_->loaded_sector_count() + pendingTileSaves_.size() + 1) * sizeof(TileArray) >
             prefetch_->residentBudget)) {
        if (auto flushed = flush_pending_saves_(); !flushed)
            return std::unexpected(std::move(flushed.error()));
    }

    auto scheduler = services_.execution.scheduler();
    if (!scheduler)
        return std::unexpected(std::move(scheduler.error()));
    auto encode = [snapshot = std::move(tiles),
                   generationLevel](std::stop_token stop) -> TaskResult<ByteArray> {
        DataStreamBuffer ds;
        if (auto level = ds.vuwrite(generationLevel); !level)
            return std::unexpected(std::move(level.error()));
        if (auto version = ds.vuwrite(ServerTile::CURRENT_SERIALIZATION_VERSION); !version)
            return std::unexpected(std::move(version.error()));
        for (std::size_t y = 0; y < WORLD_SECTOR_SIZE; ++y) {
            if (stop.stop_requested())
                return std::unexpected(TaskStopped{});
            for (std::size_t x = 0; x < WORLD_SECTOR_SIZE; ++x) {
                if (auto written = (*snapshot)(x, y).write(ds); !written)
                    return std::unexpected(std::move(written.error()));
            }
        }
        return compress(ds.take_data());
    };
    if (!saveScope_)
        saveScope_.emplace(*scheduler);
    auto task =
        SaveState::save_task<ByteArray>(scheduler->is_current(), *saveScope_, std::move(encode));
    pendingTileSaves_.push_back({sector, std::move(*key), TaskFuture<ByteArray>(std::move(task))});
    tileMemory_.resize((tileArray_->loaded_sector_count() + pendingTileSaves_.size()) *
                       sizeof(TileArray));
    return {};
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

WorldStorage::WorldStorage(WorldServices const& services)
    : services_(services),
      tileMemory_(services_.execution.world_budget()),
      db_(services.logger),
      prefetch_(std::make_unique<PrefetchState>()),
      saves_(std::make_unique<SaveState>(services_.execution.world_budget())) {}

std::expected<void, StarException> WorldStorage::initialize_() {
    auto assets = services_.content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/worldstorage.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& storageConfig = *config;
    auto encodedSectorLifetime = storageConfig.get("sectorTimeToLive");
    if (!encodedSectorLifetime)
        return std::unexpected(std::move(encodedSectorLifetime.error()));
    auto decodedSectorLifetime = json_decode<Vec2F>((*encodedSectorLifetime));
    if (!decodedSectorLifetime)
        return std::unexpected(std::move(decodedSectorLifetime.error()));
    sectorTimeToLive_ = std::move((*decodedSectorLifetime));
    auto configuredQueueLifetime = storageConfig.get<float>("generationQueueTimeToLive");
    if (!configuredQueueLifetime)
        return std::unexpected(std::move(configuredQueueLifetime.error()));
    generationQueueTimeToLive_ = std::move((*configuredQueueLifetime));
    auto budget = storageConfig.get<std::uint64_t>("residentTileBudgetBytes", 256u << 20);
    if (!budget)
        return std::unexpected(std::move(budget.error()));
    prefetch_->residentBudget = *budget;
    saves_->budget = std::clamp<std::size_t>(*budget / 8, 64u << 10, saves_->budget);
    return {};
}

StarException WorldStorage::invalidate_(StarException error, std::string context) {
    // Nested operations and subsequent teardown share one failed transaction.
    if (saves_->failure)
        return *saves_->failure;
    if (auto drained = drain_prefetches_(); !drained)
        error = error.with_related(drained.error(), "Draining world prefetches failed");
    discard_pending_saves_();
    if (db_.is_open()) {
        if (auto rollback = db_.rollback(); !rollback)
            error = error.with_related(rollback.error(), "WorldStorage rollback failed");
        else if (auto closed = db_.close(); !closed)
            error = error.with_related(closed.error(), "WorldStorage close after rollback failed");
    }
    return saves_->failure.emplace(
        WorldStorageException(std::move(context), ExceptionDiagnostic(error)));
}

bool WorldStorage::belongs_in_sector_(Sector const& sector, Vec2F const& position) const {
    WorldGeometry geometry(tileArray_->size());
    return RectF(tileArray_->sector_region(sector)).belongs(geometry.limit(position));
}

std::expected<float, StarException> WorldStorage::randomized_sector_ttl_() const {
    return services_.random.uniform_float(sectorTimeToLive_[0], sectorTimeToLive_[1]);
}

std::expected<std::pair<bool, std::size_t>, StarException>
WorldStorage::generate_sector_to_level_(SectorResources& resources, Sector const& sector,
                                        SectorGenerationLevel targetGenerationLevel,
                                        std::size_t sectorGenerationLevelLimit) {
    performance::Span span(performance::Metric::Generate);
    if (!tileArray_->sector_valid(sector))
        return std::pair<bool, std::size_t>{false, 0};

    // Rebuild only the unfinished suffix after a finite budget or reload.
    // The persisted level, not a speculative dependency, records ownership.
    using Level = SectorGenerationLevel;
    struct Step {
        Sector sector;
        Level target;
        Level pending = Level::None;
        List<Sector> dependencies;
        std::size_t cursor = 0;
    };
    std::array<Step, static_cast<unsigned>(Level::Complete)> stack{};
    stack[0].sector = sector;
    stack[0].target = targetGenerationLevel;
    std::size_t depth = 1;
    std::size_t generated = 0;
    while (depth) {
        auto& step = stack[depth - 1];
        if (step.pending == Level::None) {
            auto loaded = load_sector_to_level_(resources, step.sector, SectorLoadLevel::Loaded);
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            auto level = sectorMetadata_[step.sector].generationLevel;
            if (step.target == Level::Complete && level == Level::Terraform) {
                auto done = generatorFacade_->terraform_sector(*this, step.sector);
                if (!done)
                    return std::unexpected(std::move(done.error()));
                sectorMetadata_[step.sector].generationLevel = Level::Complete;
                auto ttl = randomized_sector_ttl_();
                if (!ttl)
                    return std::unexpected(std::move(ttl.error()));
                sectorMetadata_[step.sector].timeToLive = *ttl;
                return std::pair{true, generated + 1};
            }
            if (level >= step.target) {
                --depth;
                continue;
            }
            auto ttl = randomized_sector_ttl_();
            if (!ttl)
                return std::unexpected(std::move(ttl.error()));
            sectorMetadata_[step.sector].timeToLive = *ttl;
            step.pending = static_cast<Level>(std::to_underlying(level) + 1);
        }

        if (step.pending >= Level::CaveLiquid) {
            if (step.cursor == 0) {
                auto neighbors =
                    generatorFacade_->generation_dependencies(*this, step.sector, step.pending);
                if (!neighbors)
                    return std::unexpected(std::move(neighbors.error()));
                step.dependencies = std::move(*neighbors);
            }
            auto required = static_cast<Level>(std::to_underlying(step.pending) - 1);
            // Only siblings of a liquid barrier have independent base work.
            // Leave their actual dungeon turns in DFS order. Reserve enough
            // budget for each earlier sibling's remaining stage as well.
            if (required == Level::MicroDungeons && step.cursor == 0 &&
                sectorGenerationLevelLimit - generated >= 4) {
                SmallList<Sector, 8> cold;
                auto available = sectorGenerationLevelLimit - generated;
                for (auto const& neighbor : step.dependencies) {
                    auto state = sectorMetadata_.find_ref(neighbor);
                    auto level = state ? state->get().generationLevel : Level::None;
                    if (level >= required)
                        continue;
                    auto cost = level == Level::None ? 2u : 1u;
                    if (cost > available)
                        break;
                    available -= cost;
                    if (level == Level::None)
                        cold.push_back(neighbor);
                }
                if (cold.size() > 1) {
                    // Entity loading may reenter activation. Keep only keys,
                    // then revalidate the *whole* set after the last callback.
                    for (auto const& key : cold) {
                        if (auto loaded = load_sector_to_level_(resources, key, SectorLoadLevel::Loaded);
                            !loaded)
                            return std::unexpected(std::move(loaded.error()));
                    }
                    auto stale = std::ranges::remove_if(cold, [&](Sector const& key) {
                        return sector_load_level(key) != SectorLoadLevel::Loaded ||
                               sector_generation_level(key) != Level::None;
                    });
                    cold.erase(stale.begin(), stale.end());
                    if (cold.size() > 1 && sector_generation_level(step.sector) < step.pending) {
                        if (auto done = generatorFacade_->generate_base_wave(*this, cold); !done)
                            return std::unexpected(std::move(done.error()));
                        for (auto const& key : cold)
                            sectorMetadata_[key].generationLevel = Level::BaseTiles;
                        generated += cold.size();
                    }
                }
            }
            while (step.cursor < step.dependencies.size()) {
                auto neighbor = step.dependencies[step.cursor];
                auto state = sectorMetadata_.find_ref(neighbor);
                if (!state || state->get().loadLevel != SectorLoadLevel::Loaded ||
                    state->get().generationLevel < required)
                    break;
                ++step.cursor;
            }
            if (step.cursor < step.dependencies.size()) {
                auto& child = stack[depth++];
                child.sector = step.dependencies[step.cursor++];
                child.target = required;
                child.pending = Level::None;
                child.cursor = 0;
                continue;
            }
        }
        // Loading a dependency can invoke an entity hook which activates
        // this sector. Resume from its new level rather than painting twice.
        if (sectorMetadata_[step.sector].generationLevel >= step.pending) {
            step.pending = Level::None;
            step.cursor = 0;
            continue;
        }
        auto done = generatorFacade_->generate_sector_level(*this, step.sector, step.pending);
        if (!done)
            return std::unexpected(std::move(done.error()));
        sectorMetadata_[step.sector].generationLevel = step.pending;
        if (step.pending == step.target)
            --depth;
        else {
            step.pending = static_cast<Level>(std::to_underlying(step.pending) + 1);
            step.cursor = 0;
        }
        if (++generated >= sectorGenerationLevelLimit)
            break;
    }
    return std::pair{depth == 0, generated};
}

std::expected<void, StarException>
WorldStorage::load_sector_to_level_(SectorResources& resources, Sector const& sector,
                                    SectorLoadLevel targetLoadLevel) {
    performance::Span span(performance::Metric::Load);
    if (!tileArray_->sector_valid(sector))
        return {};
    auto& metadata = sectorMetadata_[sector];
    if (metadata.loadLevel >= targetLoadLevel)
        return {};
    if (auto drained = await_save_(); !drained)
        return drained;
    if (auto flushed = flush_pending_saves_(); !flushed)
        return flushed;
    if (auto loaded = resources.load_factory(); !loaded)
        return std::unexpected(std::move(loaded.error()));
    performance::Span activation(performance::Metric::SectorActivation);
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
                    auto operationResult1 =
                        load_sector_to_level_(resources, adjacentSector, stepDownLoad);
                    if (!operationResult1)
                        return std::unexpected(std::move(operationResult1.error()));
                }
            }
        }
        if (currentLoad == SectorLoadLevel::Tiles) {
            std::optional<TileSectorStore> prefetched =
                take_prefetched_tile_sector_(sector, resources.content.publication());
            performance::counter(prefetched ? performance::Metric::PrefetchHit
                                            : performance::Metric::PrefetchMiss,
                                 1);
            if (prefetched) {
                tileArray_->load_sector(sector, std::move(prefetched->tiles));
                world_impl::invalidate_collision_cache(*tileArray_,
                                                       tileArray_->sector_region(sector));
                metadata.generationLevel = prefetched->generationLevel;
            } else {
                auto autofoundResult1 = tile_sector_key_(sector);
                if (!autofoundResult1)
                    return std::unexpected(std::move(autofoundResult1.error()));
                auto autofoundResult2 = db_.find((*autofoundResult1));
                if (!autofoundResult2)
                    return std::unexpected(std::move(autofoundResult2.error()));
                auto found = std::move((*autofoundResult2));
                if (found) {
                    auto autosectorStoreResult1 = read_tile_sector_(resources, *found);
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
            }
            tileMemory_.resize((tileArray_->loaded_sector_count() + pendingTileSaves_.size()) *
                               sizeof(TileArray));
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
                    auto entity = resources.factory->load_versioned_entity(entityStore);
                    if (entity) {
                        addedEntities.push_back(std::move(*entity));
                    } else {
                        auto logged =
                            services_.logger.warn_exception(Star::format("Failed to deserialize "
                                                                         "entity in sector {}",
                                                                         sector),
                                                            ExceptionDiagnostic(entity.error()));
                        if (!logged)
                            return std::unexpected(std::move(logged.error()));
                        if (services_.logger.loggable(LogLevel::Debug)) {
                            auto stored = entityStore.to_json().repr();
                            if (!stored)
                                return std::unexpected(std::move(stored.error()));
                            if (auto details = services_.logger.debug("Stored entity: {}", *stored);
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
                        return std::unexpected(
                            with_entity_context(std::move(operationResult1.error()), *entity,
                                                "reserveId"));
                    auto operationResult2 =
                        generatorFacade_->init_entity(*this, (*operationResult1), entity);
                    if (!operationResult2)
                        return std::unexpected(std::move(operationResult2.error()));
                }
                {
                    auto indexed = entityMap_->add_entity(entity);
                    if (!indexed) {
                        indexed.error() =
                            with_entity_context(std::move(indexed.error()), *entity, "register");
                        // The rejected owner retains its own applied footprint even
                        // if initialization reentered and another entity took its ID.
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
                        return std::unexpected(
                            with_entity_context(std::move(added.error()), *entity, "register"));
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
WorldStorage::unload_sector_to_level_(SectorResources& resources, Sector const& sector,
                                      SectorLoadLevel targetLoadLevel, bool force) {
    cancel_prefetch_(sector);
    if (!tileArray_->sector_valid(sector) || targetLoadLevel == SectorLoadLevel::Loaded)
        return true;

    if (auto drained = await_save_(); !drained)
        return std::unexpected(std::move(drained.error()));
    auto& metadata = sectorMetadata_[sector];
    bool entitiesOverlap = false;
    if (entityMap_) {
        if (auto loaded = resources.load_factory(); !loaded)
            return std::unexpected(std::move(loaded.error()));
        List<EntityHandle> entitiesToStore;
        List<EntityHandle> entitiesToRemove;
        bool pinned = false;
        auto inspect =
            [&](EntityHandle handle,
                std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
            if (pinned)
                return {};
            auto position = entity->position();
            if (!belongs_in_sector_(sector, position)) {
                if (auto entitySector = sector_for_position(Vec2I(position))) {
                    if (auto p = sectorMetadata_.find_ref(*entitySector))
                        entitiesOverlap |= p->get().timeToLive > 0.0f;
                }
                return {};
            }

            // Force overrides a master's TTL, never replication ownership.
            if (entity->is_slave()) {
                pinned = true;
                return {};
            }
            if (!force) {
                auto keep = generatorFacade_->entity_keep_alive(*this, entity);
                if (!keep)
                    return std::unexpected(std::move(keep.error()));
                if (*keep) {
                    pinned = true;
                    return {};
                }
            }
            auto persistent = generatorFacade_->entity_persistent(*this, entity);
            if (!persistent)
                return std::unexpected(std::move(persistent.error()));
            (*persistent ? entitiesToStore : entitiesToRemove).push_back(handle);
            return {};
        };
        auto scanned = entityMap_->for_each_live_in(RectF(tileArray_->sector_region(sector)),
                                                    std::ref(inspect));
        if (!scanned)
            return std::unexpected(std::move(scanned.error()));
        if (pinned)
            return false;

        // Earlier uninit hooks may have removed or replaced a later candidate.
        for (auto handle : entitiesToRemove) {
            auto entity = entityMap_->remove_entity(handle);
            if (!entity)
                continue;
            if (auto retired = generatorFacade_->destruct_entity(*this, entity); !retired)
                return std::unexpected(std::move(retired.error()));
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
            for (auto handle : entitiesToStore) {
                auto entity = entityMap_->remove_entity(handle);
                if (!entity)
                    continue;
                if (auto retired = generatorFacade_->destruct_entity(*this, entity); !retired)
                    return std::unexpected(std::move(retired.error()));
                auto position = entity->position();
                if (auto uniqueId = entity->unique_id()) {
                    auto added = storedUniques.add(*uniqueId, {sector, position});
                    if (!added)
                        return std::unexpected(std::move(added.error()));
                }
                auto stored = resources.factory->store_versioned_entity(entity);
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
                saves_->forget(*operationResult1);
                auto operationResult3 =
                    write_changed_(StoreType::EntitySector, *operationResult1, *operationResult2);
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
                // A neighbouring live entity can pin these tiles after their
                // entities retire. Drop only rebuildable geometry, once per
                // transition, without shortening TTL or breaking the pin.
                if (entitiesOverlap && tileArray_->loaded_sector_count() * sizeof(TileArray) >=
                                           prefetch_->residentBudget) {
                    tileArray_->visit_loaded_sectors(tileArray_->sector_region(sector),
                                                     [](TileArray& tiles, RectI const& window,
                                                        Vec2I const&) {
                                                         for (int x = window.x_min();
                                                              x < window.x_max(); ++x)
                                                             for (int y = window.y_min();
                                                                  y < window.y_max(); ++y) {
                                                                 auto& tile = tiles(x, y);
                                                                 tile.collisionCache.clear();
                                                                 tile.collisionCacheDirty = true;
                                                             }
                                                     });
                }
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
            auto tiles = tileArray_->unload_sector(sector);
            world_impl::invalidate_collision_cache(*tileArray_, tileArray_->sector_region(sector));
            if constexpr (Star::DEBUG_ENABLED)
                Star::star_assert_failed(tiles);
            auto stored = store_tile_sector_(sector, metadata.generationLevel, std::move(tiles));
            if (!stored)
                return std::unexpected(std::move(stored.error()));
            sectorMetadata_.remove(sector);
            saves_->orderInvalidated = true;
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

std::expected<void, StarException> WorldStorage::sync_sector_(SectorResources& resources,
                                                              Sector const& sector) {
    if (!tileArray_->sector_valid(sector))
        return {};
    if (auto loaded = resources.load_factory(); !loaded)
        return std::unexpected(std::move(loaded.error()));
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
                auto stored = resources.factory->store_versioned_entity(entity);
                if (!stored)
                    return std::unexpected(std::move(stored.error()));
                sectorStore.push_back(std::move(*stored));
            }
        }
        auto key = entity_sector_key_(sector);
        if (!key)
            return std::unexpected(std::move(key.error()));
        auto raw = serialize_entities_(sectorStore);
        if (!raw)
            return std::unexpected(std::move(raw.error()));
        saves_->capture_raw(StoreType::EntitySector, std::move(*key), std::move(*raw), sector,
                            std::move(storedUniques));
    }

    if (metadata.loadLevel >= SectorLoadLevel::Tiles) {
        auto tiles = std::as_const(*tileArray_).sector_array(sector);
        if (!tiles)
            return std::unexpected(
                StarException(WorldStorageException("Tile sector is marked loaded but missing")));
        auto key = tile_sector_key_(sector);
        if (!key)
            return std::unexpected(std::move(key.error()));
        saves_->capture_tiles(sector, std::move(*key), metadata.generationLevel, tiles->get());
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
    auto key = sector_unique_key_(sector);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto found = db_.find(*key);
    if (!found)
        return std::unexpected(std::move(found.error()));

    bool membershipChanged = !sectorUniques.empty();
    if (*found) {
        auto previous = read_sector_unique_store_(**found);
        if (!previous)
            return std::unexpected(std::move(previous.error()));
        membershipChanged = previous->size() != sectorUniques.size();
        for (auto const& uniqueId : *previous) {
            if (!sectorUniques.contains(uniqueId)) {
                if (auto removed = remove_unique_index_entry_(uniqueId, sector); !removed)
                    return std::unexpected(std::move(removed.error()));
                membershipChanged = true;
            }
        }
    }
    // Positions can change even when the same IDs still belong to this sector.
    for (auto const& [uniqueId, location] : sectorUniques) {
        if (auto indexed = set_unique_index_entry_(uniqueId, location); !indexed)
            return indexed;
    }
    if (!membershipChanged)
        return {};

    if (sectorUniques.empty()) {
        if (auto erased = db_.erase(*key); !erased)
            return std::unexpected(std::move(erased.error()));
    } else {
        auto data = write_sector_unique_store_(SectorUniqueStore::from(sectorUniques.key_view()));
        if (!data)
            return std::unexpected(std::move(data.error()));
        if (auto stored = db_.insert(*key, *data); !stored)
            return std::unexpected(std::move(stored.error()));
    }
    return {};
}

std::expected<void, StarException>
WorldStorage::merge_sector_uniques_(Sector const& sector, UniqueIndexStore const& sectorUniques) {
    auto key = sector_unique_key_(sector);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto found = db_.find(*key);
    if (!found)
        return std::unexpected(std::move(found.error()));

    SectorUniqueStore members;
    if (*found) {
        auto previous = read_sector_unique_store_(**found);
        if (!previous)
            return std::unexpected(std::move(previous.error()));
        members = std::move(*previous);
    }
    bool membershipChanged = false;
    for (auto const& [uniqueId, location] : sectorUniques) {
        if (auto indexed = set_unique_index_entry_(uniqueId, location); !indexed)
            return indexed;
        if (members.add(uniqueId))
            membershipChanged = true;
    }
    if (!membershipChanged)
        return {};

    auto data = write_sector_unique_store_(members);
    if (!data)
        return std::unexpected(std::move(data.error()));
    if (auto stored = db_.insert(*key, *data); !stored)
        return std::unexpected(std::move(stored.error()));
    return {};
}

std::expected<std::optional<WorldStorage::SectorAndPosition>, StarException>
WorldStorage::get_unique_index_entry_(String const& uniqueId) {
    if (auto drained = await_save_(); !drained)
        return std::unexpected(
            invalidate_(std::move(drained.error()), "Autosave before index read"));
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
    auto key = unique_index_key_(uniqueId);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto found = db_.find(*key);
    if (!found)
        return std::unexpected(std::move(found.error()));
    if (*found) {
        auto parsed = read_unique_index_store_(**found);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        uniqueIndex = std::move(*parsed);
    }
    auto inserted = uniqueIndex.insert(uniqueId, sectorAndPosition);
    if (!inserted.second) {
        if (inserted.first->second == sectorAndPosition)
            return {};
        inserted.first->second = sectorAndPosition;
    }
    auto data = write_unique_index_store_(uniqueIndex);
    if (!data)
        return std::unexpected(std::move(data.error()));
    if (auto stored = db_.insert(*key, *data); !stored)
        return std::unexpected(std::move(stored.error()));
    return {};
}

std::expected<void, StarException> WorldStorage::remove_unique_index_entry_(String const& uniqueId,
                                                                            Sector const& sector) {
    auto key = unique_index_key_(uniqueId);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto found = db_.find(*key);
    if (!found)
        return std::unexpected(std::move(found.error()));
    if (!*found)
        return {};

    auto uniqueIndex = read_unique_index_store_(**found);
    if (!uniqueIndex)
        return std::unexpected(std::move(uniqueIndex.error()));
    auto entry = uniqueIndex->find(uniqueId);
    if (entry == uniqueIndex->end() || entry->second.first != sector)
        return {};

    uniqueIndex->erase(entry);
    if (uniqueIndex->empty()) {
        if (auto erased = db_.erase(*key); !erased)
            return std::unexpected(std::move(erased.error()));
    } else {
        auto data = write_unique_index_store_(*uniqueIndex);
        if (!data)
            return std::unexpected(std::move(data.error()));
        if (auto stored = db_.insert(*key, *data); !stored)
            return std::unexpected(std::move(stored.error()));
    }
    return {};
}

}  // namespace Star
