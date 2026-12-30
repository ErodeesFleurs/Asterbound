import std;
import star.byte_array;
import star.casting;
import star.format;
import star.game_types;
import star.json;
import star.json_codec;
import star.json_diagnostic;
import star.json_schema;
import star.json_extra;
import star.list;
import star.map;
import star.math_common;
import star.ordered_map;
import star.performance;
import star.rect;
import star.set;
import star.small_vector;
import star.string;
import star.vector;

import star.content_runtime;
import star.dungeon_generator;
import star.generation_profile;
import star.player;
import star.root;
import star.spawner;
import star.versioning_database;
import star.world;
import star.world_client_state;
import star.world_geometry;
import star.tile_sector_array;
import star.world_tiles;
import star.world_server;
import star.world_services;
import star.execution;
import star.world_pressure;
import star.world_simulation;
import star.world_storage;
import star.world_structure;
import star.world_template;

namespace Star {

std::expected<void, StarException> WorldServer::WorldPersistence::finish_close(
    WorldServer const& world, ContentSnapshot const& content, std::optional<StarException> error) {
    // Storage destruction is rollback-only. Never commit a partial world or a failed teardown.
    if (!initialized_ || error) {
        storage.reset();
        if (error)
            return std::unexpected(std::move(*error));
        return {};
    }
    if (auto saved = write_metadata(content, world.metadata_, *world.worldState_.worldTemplate,
                                    *world.spawner_);
        !saved) {
        storage.reset();
        return saved;
    }
    return storage->close();
}

std::expected<void, StarException> WorldServer::request_save() {
    if (persistence_.saveRequested)
        performance::counter(performance::Metric::SaveCoalesced, 1);
    persistence_.saveRequested = true;
    if (auto result = poll_save(); !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<bool, StarException> WorldServer::poll_save() {
    auto idle = persistence_.storage->poll_save();
    if (!idle || !*idle || !persistence_.saveRequested)
        return idle;
    // Sample metadata and sectors in the same owner turn, including on a
    // coalesced request. Never pair a queued template with a newer entity set.
    persistence_.saveRequested = false;
    auto binding = services().content.pin();
    if (auto saved = persistence_.write_metadata(binding.snapshot(), metadata_,
                                                 *worldState_.worldTemplate, *spawner_, true);
        !saved)
        return std::unexpected(std::move(saved.error()));
    return false;
}

std::expected<void, StarException>
WorldServer::WorldPersistence::sync(WorldServer const& world, ContentSnapshot const& content) {
    saveRequested = false;
    if (auto saved = write_metadata(content, world.metadata_, *world.worldState_.worldTemplate,
                                    *world.spawner_);
        !saved)
        return saved;
    return storage->sync();
}

std::expected<WorldChunks, StarException>
WorldServer::WorldPersistence::read_chunks(WorldServer const& world,
                                           ContentSnapshot const& content) {
    if (auto saved = write_metadata(content, world.metadata_, *world.worldState_.worldTemplate,
                                    *world.spawner_);
        !saved)
        return std::unexpected(std::move(saved.error()));
    return storage->read_chunks();
}

namespace {
template <typename State>
constexpr auto SPAWN_SCHEMA =
    json_schema(json_fields::required("playerStart", &State::playerStart),
                json_fields::required("respawnInWorld", &State::respawnInWorld),
                json_fields::required("adjustPlayerStart", &State::adjustPlayerStart));

template <typename State>
constexpr auto STRUCTURE_SCHEMA =
    json_schema(json_fields::
                    required("centralStructure", &State::centralStructure,
                             json_fields::
                                 converted([](Json const&
                                                  value) { return WorldStructure::create(value); },
                                           &WorldStructure::store)),
                json_fields::required("protectedDungeonIds", &State::protectedDungeonIds,
                                      json_fields::converted(
                                          [](Json const& value) {
                                              return json_to_set<StableHashSet<
                                                  DungeonId>>(value, json_decode<std::uint64_t>);
                                          },
                                          [](auto const& ids) { return json_from_set(ids); })),
                json_fields::required("worldProperties", &State::worldProperties));

template <typename Actor>
constexpr auto DUNGEON_ACTOR_SCHEMA =
    json_schema(json_fields::required("position", &Actor::position),
                json_fields::required("npc", &Actor::npc),
                json_fields::required("variant", &Actor::variant));
}  // namespace

JsonArray WorldServer::Metadata::stored_actors() const {
    JsonArray records;
    for (auto const& [sector, population] : dungeonActors)
        for (auto const& actor : population.waiting)
            records.emplace_back(DUNGEON_ACTOR_SCHEMA<DungeonActor>.encode_infallible(actor));
    return records;
}

std::expected<void, StarException> WorldServer::WorldPersistence::read_metadata(
    Root& root, ContentSnapshot const& content, Metadata& state,
    std::shared_ptr<WorldTemplate>& loadedTemplate, Spawner& spawner) {
    auto resources = content.snapshot<DungeonDefinitions, VersioningDatabase>();
    if (!resources)
        return std::unexpected(std::move(resources.error()));
    auto const& versioningDatabase = resources->get<VersioningDatabase>().get();

    auto stored = storage->world_metadata();
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    auto metadata = versioningDatabase.load_versioned_json(*stored, "WorldMetadata");
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));

    using namespace json_fields;
    if (auto fields = SPAWN_SCHEMA<Metadata>.read_into(*metadata, state); !fields)
        return fields;
    if (auto loaded = read_fields(*metadata, required("worldTemplate", loadedTemplate,
                                                      [&](Json const& value) {
                                                          return WorldTemplate::create(root, value);
                                                      }));
        !loaded)
        return loaded;
    if (auto fields = STRUCTURE_SCHEMA<Metadata>.read_into(*metadata, state); !fields)
        return fields;
    auto spawningEnabled = metadata->get<bool>("spawningEnabled");
    if (!spawningEnabled)
        return std::unexpected(std::move(spawningEnabled.error()));
    spawner.set_active(*spawningEnabled);

    // Old worlds already spawned their inhabitants. Never reconstruct a plan
    // from the template: an absent record may also mean the actor was killed.
    auto actors = metadata->get<JsonArray>("dungeonActors", {});
    if (!actors)
        return std::unexpected(std::move(actors.error()));
    for (auto const& record : *actors) {
        DungeonActor actor;
        if (auto decoded = DUNGEON_ACTOR_SCHEMA<DungeonActor>.read_into(record, actor); !decoded)
            return decoded;
        auto const size = storage->tile_array()->size();
        auto inside = [](float const& position, unsigned extent) {
            return is_finite(position) && position >= 0 &&
                   position < static_cast<float>(std::numeric_limits<int>::max()) &&
                   position < static_cast<float>(extent);
        };
        if (!inside(actor.position[0], size[0]) || !inside(actor.position[1], size[1]))
            return std::unexpected(WorldServerException("Dungeon actor outside the saved world"));
        auto sector = storage->tile_array()->sector_for(Vec2I(actor.position));
        state.dungeonActors[sector].waiting.push_back(std::move(actor));
    }

    // Commit entries in save order, including a valid prefix before a bad pair.
    auto readDungeons =
        [&]<typename T>(String const& key,
                        HashMap<DungeonId, T>& target) -> std::expected<void, StarException> {
        target.clear();
        auto entries = json_detail::require_field(*metadata, key);
        if (!entries)
            return std::unexpected(
                json_diagnostic::child<JsonArray>(std::move(entries.error()), *metadata, key));
        auto array = entries->get().array_ref();
        if (!array)
            return std::unexpected(
                json_diagnostic::child<JsonArray>(std::move(array.error()), *metadata, key));
        for (std::size_t i = 0; i < array->get().size(); ++i) {
            auto const& pair = array->get()[i];
            auto id = pair.get<std::int64_t>(0);
            if (!id)
                return std::unexpected(
                    json_diagnostic::at(json_diagnostic::at(std::move(id.error()), i), key.utf8()));
            auto value = pair.get<T>(1);
            if (!value)
                return std::unexpected(
                    json_diagnostic::at(json_diagnostic::at(std::move(value.error()), i),
                                        key.utf8()));
            target.set(*id, *value);
        }
        return {};
    };
    if (auto gravity = readDungeons("dungeonIdGravity", state.dungeonIdGravity); !gravity)
        return gravity;
    return readDungeons("dungeonIdBreathable", state.dungeonIdBreathable);
}

std::expected<void, StarException>
WorldServer::WorldPersistence::write_metadata(ContentSnapshot const& content, Metadata const& state,
                                              WorldTemplate const& worldTemplate,
                                              Spawner const& spawner, bool autosave) {
    auto versioning = content.get<VersioningDatabase>();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    auto versioningDatabase = std::move(*versioning);

    auto templateData = worldTemplate.store();
    if (!templateData)
        return std::unexpected(std::move(templateData.error()));
    JsonObject metadata;
    metadata.reserve(state.dungeonActors.empty() ? 10 : 11);
    if (auto fields = SPAWN_SCHEMA<Metadata>.encode_into(metadata, state); !fields)
        return fields;
    metadata.set("worldTemplate", std::move(*templateData));
    if (auto fields = STRUCTURE_SCHEMA<Metadata>.encode_into(metadata, state); !fields)
        return fields;
    metadata.set("spawningEnabled", spawner.active());
    auto dungeonPairs = [](auto const& values) {
        JsonArray pairs;
        pairs.reserve(values.size());
        for (auto const& [id, value] : values)
            pairs.emplace_back(JsonArray{id, value});
        return pairs;
    };
    metadata.set("dungeonIdGravity", dungeonPairs(state.dungeonIdGravity));
    metadata.set("dungeonIdBreathable", dungeonPairs(state.dungeonIdBreathable));

    if (!state.dungeonActors.empty())
        metadata.set("dungeonActors", state.stored_actors());
    auto metadataResult =
        versioningDatabase->make_current_versioned_json("WorldMetadata", Json(std::move(metadata)));
    if (!metadataResult)
        return std::unexpected(std::move(metadataResult.error()));
    if (autosave)
        return storage->request_save(std::move(*metadataResult));
    return storage->set_world_metadata(*metadataResult);
}

std::expected<bool, StarException>
WorldServer::WorldPersistence::signal_region(RectI const& region, bool generatingDungeon,
                                             WorldStorage::Interest interest) {
    auto sectorsResult = storage->sectors_for_region(region);
    if (!sectorsResult)
        return std::unexpected(std::move(sectorsResult.error()));
    auto sectors = std::move(*sectorsResult);
    if (generatingDungeon) {
        // When generating a dungeon, all sector activations should immediately
        // load whatever is available and make the sector active for writing, but
        // should trigger no generation (for world generation speed).
        for (auto const& sector : sectors) {
            if (auto loaded = storage->load_sector(sector); !loaded)
                return std::unexpected(std::move(loaded.error()));
        }
    } else {
        if (!generationBudget.count())
            interest = WorldStorage::Interest::Required;
        for (auto const& sector : sectors) {
            if (auto queued = storage->queue_sector_activation(sector, interest); !queued)
                return std::unexpected(std::move(queued.error()));
        }
    }
    for (auto const& sector : sectors) {
        if (!storage->sector_active(sector))
            return false;
    }
    return true;
}

std::expected<void, StarException>
WorldServer::WorldPersistence::generate_region(RectI const& region) {
    auto sectors = storage->sectors_for_region(region);
    if (!sectors)
        return std::unexpected(std::move(sectors.error()));
    for (auto sector : std::move(*sectors)) {
        if (auto activated = storage->activate_sector(sector); !activated)
            return activated;
    }
    return {};
}

std::expected<bool, StarException>
WorldServer::WorldPersistence::region_active(RectI const& region) {
    auto sectors = storage->sectors_for_region(region);
    if (!sectors)
        return std::unexpected(std::move(sectors.error()));
    for (auto const& sector : std::move(*sectors)) {
        if (!storage->sector_active(sector))
            return false;
    }
    return true;
}

void WorldServer::WorldPersistence::observe_tick(std::chrono::steady_clock::duration elapsed,
                                                 std::chrono::duration<double> interval) {
    if (!adaptive_generation())
        return;
    // Charge the whole turn, including replication. Back off by a quarter on a
    // miss, but restore only one sixteenth per turn with at least 10% to spare.
    if (elapsed > interval)
        terrainShare_ = std::max(FULL_SHARE / 4, terrainShare_ * 3 / 4);
    else if (elapsed <= interval * 0.9 && terrainShare_ < FULL_SHARE)
        ++terrainShare_;
}

std::chrono::steady_clock::duration WorldServer::WorldPersistence::terrain_allowance(
    std::chrono::steady_clock::duration headroom) const {
    using Duration = std::chrono::steady_clock::duration;
    auto available = std::clamp<Duration>(headroom, Duration::zero(), generationBudget);
    if (!adaptive_generation() || terrainShare_ == FULL_SHARE ||
        available <= std::chrono::microseconds(1))
        return available;
    return std::max<Duration>(std::chrono::microseconds(1), available * terrainShare_ / FULL_SHARE);
}

std::expected<void, StarException>
WorldServer::WorldPersistence::update(WorldServer& world,
                                      std::chrono::steady_clock::time_point tickStart,
                                      std::chrono::duration<double> interval) {
    using Timer = std::chrono::steady_clock;
    using View = WorldStorage::GenerationView;
    using Interest = WorldStorage::Interest;
    if (auto idle = world.poll_save(); !idle)
        return std::unexpected(std::move(idle.error()));
    auto tick = world.should_run_this_step_(UpdateTiming::StorageTick);
    if (!tick)
        return std::unexpected(std::move(tick.error()));
    if (auto delta = *tick) {
        float const elapsed = static_cast<float>(*delta) * world.services().timing.time_step();
        if (auto result = storage->tick(elapsed, std::cref(world.worldId_)); !result)
            return result;
    }

    auto generate = world.should_run_this_step_(UpdateTiming::StorageGenerate);
    if (!generate)
        return std::unexpected(std::move(generate.error()));
    auto const& pending = world.metadata_.dungeonActors;
    using Sector = WorldStorage::Sector;
    auto ready = [&](Sector sector) {
        return storage->sector_load_level(sector) == SectorLoadLevel::Loaded &&
               storage->sector_generation_level(sector) == SectorGenerationLevel::Complete;
    };
    bool const sliced = actorBudget.count() != 0;
    bool const live = generationBudget.count() != 0;
    // Reserve the end of the tick for removal, replies and replication.
    auto now = Timer::now();
    auto headroom = std::chrono::duration_cast<Timer::duration>(interval * 0.8) - (now - tickStart);
    auto allowance = terrain_allowance(headroom);
    auto deadline = now + allowance;
    if (generation::gProfile)
        generation::gProfile->asyncBudgetUs =
            adaptive_generation()
                ? std::chrono::duration_cast<std::chrono::microseconds>(allowance).count()
                : 0;
    bool spare = live && deadline > now + std::chrono::microseconds(500) &&
                 (!world.replication_.clients.empty() || storage->pending_arrival(now)) &&
                 storage->spare_capacity();
    // A burst of warps can exhaust the local prefetch allowance for many
    // seconds. Current views need no speculative reservation. Admit only one
    // demand step between scheduled turns, never under shared storage pressure.
    bool catchUp = false;
    if (!*generate && !spare && adaptive_generation() && world.replication_.clients.size() > 1 &&
        allowance >= std::chrono::milliseconds(2)) {
        auto& pressure = world.services().execution.world_budget();
        catchUp = !pressure.saturated() && !pressure.storage_pressure();
    }
    bool run = generate->has_value() || spare || catchUp;
    SmallVector<View, 4> views;
    if (run || (sliced && !pending.empty())) {
        for (auto const& [id, client] : world.replication_.clients) {
            auto window = RectF(client->clientState->window());
            auto player = world.get<Player>(client->clientState->player_id());
            if (!player && window.is_empty())
                continue;
            views.emplace_back(window, player ? player->position() : window.center(),
                               player ? player->velocity() : Vec2F{});
        }
    }

    auto const& geometry = world.worldState_.geometry();
    if (run) {
        auto limit = world.processing_limit_(ProcessingLimit::StorageGenerate);
        if (!limit)
            return std::unexpected(std::move(limit.error()));
        if (live && views.size() > 1) {
            auto const pivot = static_cast<std::ptrdiff_t>(firstViewer % views.size());
            std::rotate(views.begin(), views.begin() + pivot, views.end());
            ++firstViewer;
        }

        if (live && asyncGeneration)
            storage->tune_prediction(std::span<View>(views));

        WorldStorage::GenerationPriorityPositions predictions;
        for (auto const& view : views) {
            if (view.lead != Vec2F{}) {
                auto target = view.player + view.lead;
                predictions.push_back(target);
                if (spare && *limit != 0) {
                    // Extend just the leading edge, not an entire second window.
                    // At flight speed the projection can skip several cold
                    // sectors. Prepare the first column beyond the camera
                    // rather than activating residents far down the route.
                    auto direction = view.lead / vmag(view.lead);
                    auto reach = std::min(float(WORLD_SECTOR_SIZE * 2),
                                          std::max(view.halfSize[0], view.halfSize[1]));
                    auto edge =
                        adaptive_generation()
                            ? view.player + direction * (reach + std::min(vmag(view.lead),
                                                                          float(WORLD_SECTOR_SIZE)))
                            : target + direction * reach;
                    if (auto sector = storage->sector_for_position(Vec2I(edge.floor()));
                        sector && !ready(*sector))
                        if (auto queued =
                                storage->queue_sector_activation(*sector, Interest::Forecast);
                            !queued)
                            return queued;
                }
            }
            if (!sliced || pending.empty() || (live && !spare))
                continue;
            constexpr float PREHEAT = 3.f * WORLD_SECTOR_SIZE;
            std::optional<Sector> next;
            View::Priority best;
            for (auto const& [sector, population] : pending) {
                if (ready(sector))
                    continue;
                auto bounds = RectF(storage->tile_array()->sector_region(sector));
                auto priority = view.priority(geometry, bounds);
                if (std::get<1>(priority) <= PREHEAT * PREHEAT && (!next || priority < best)) {
                    best = priority;
                    next = sector;
                }
            }
            if (next)
                if (auto queued =
                        storage->queue_sector_activation(*next, live ? Interest::Forecast
                                                                     : Interest::Required);
                    !queued)
                    return queued;
        }
        std::optional<WorldStorage::GenerationSlice> slice;
        if (live) {
            storage->finish_interest(now);
            slice.emplace(std::span<View const>(views), deadline, !*generate, asyncGeneration,
                          catchUp);
            if (catchUp && *limit != 0)
                *limit = 1;
        }
        if (auto generated = storage->generate_queue(
                *limit,
                [&] {
                    WorldStorage::GenerationPriorityPositions positions;
                    for (auto const& view : views)
                        positions.push_back(view.player);
                    return positions;
                },
                [&] { return std::move(predictions); }, sliced, slice);
            !generated)
            return generated;
    } else if (live) {
        storage->finish_interest(now);
    }

    // Use the saved per-sector lists as the queue, not a second set of
    // resident identities. Rebuild only the runnable order: a sector can
    // unload, be synchronously drained, or come back from a partial save.
    if (pending.empty())
        return {};
    SmallVector<std::pair<View::Priority, Sector>, 8> runnable;
    for (auto const& [sector, population] : pending) {
        if (!ready(sector) || population.activating)
            continue;
        View::Priority best{3, std::numeric_limits<float>::max(), 0.f};
        auto bounds = RectF(storage->tile_array()->sector_region(sector));
        for (auto const& view : views)
            best = std::min(best, view.priority(geometry, bounds));
        runnable.emplace_back(best, sector);
    }
    if (runnable.empty())
        return {};
    std::sort(runnable.begin(), runnable.end());
    // StorageGenerate need not run every tick. Keep the independent actor
    // budget moving, finishing any started registration and Lua init atomically.
    // Charge preceding entity, weather and terrain work before admitting
    // more Lua initializers. One resident always progresses, even on overrun.
    auto actorDeadline = Timer::now() + actorBudget;
    if (sliced && adaptive_generation())
        actorDeadline = std::min(actorDeadline, now + headroom);
    for (auto const& [priority, sector] : runnable) {
        while (pending.contains(sector) && ready(sector)) {
            if (auto result = world.activate_dungeon_actors_(sector, sliced); !result)
                return result;
            if (sliced && Timer::now() >= actorDeadline)
                return {};
        }
    }
    return {};
}

}  // namespace Star
