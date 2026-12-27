import std;
import star.byte_array;
import star.casting;
import star.format;
import star.game_types;
import star.json;
import star.json_diagnostic;
import star.json_schema;
import star.json_extra;
import star.list;
import star.map;
import star.ordered_map;
import star.performance;
import star.rect;
import star.set;
import star.small_vector;
import star.string;
import star.vector;

import star.content_runtime;
import star.dungeon_generator;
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
template <typename Actor>
constexpr auto DUNGEON_ACTOR_SCHEMA = json_schema(
    json_fields::required("position", &Actor::position,
                          json_fields::converted(json_decode<Vec2F>, json_from_vec2f)),
    json_fields::required("npc", &Actor::npc),
    json_fields::required("variant", &Actor::variant,
                          json_fields::converted(json_decode<Json>,
                                                 [](Json const& value) { return value; })));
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
    auto metadata = versioningDatabase.load_versioned_json(std::move(*stored), "WorldMetadata");
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));

    using namespace json_fields;
    bool spawningEnabled;
    if (auto fields =
            read_fields(*metadata, required("playerStart", state.playerStart),
                        required("respawnInWorld", state.respawnInWorld),
                        required("adjustPlayerStart", state.adjustPlayerStart),
                        required("worldTemplate", loadedTemplate,
                                 [&](Json const& value) {
                                     return WorldTemplate::create(root, value);
                                 }),
                        required("centralStructure", state.centralStructure,
                                 [](Json const& value) { return WorldStructure::create(value); }),
                        required("protectedDungeonIds", state.protectedDungeonIds,
                                 [](Json const& value) {
                                     return json_to_set<
                                         StableHashSet<DungeonId>>(value,
                                                                   json_decode<std::uint64_t>);
                                 }),
                        required("worldProperties", state.worldProperties),
                        required("spawningEnabled", spawningEnabled));
        !fields)
        return fields;
    spawner.set_active(spawningEnabled);

    // Old worlds already spawned their inhabitants. Never reconstruct a plan
    // from the template: an absent record may also mean the actor was killed.
    auto actors = metadata->get<JsonArray>("dungeonActors", {});
    if (!actors)
        return std::unexpected(std::move(actors.error()));
    for (auto const& record : *actors) {
        DungeonActor actor;
        if (auto decoded = DUNGEON_ACTOR_SCHEMA<DungeonActor>.read_into(record, actor); !decoded)
            return decoded;
        auto size = storage->tile_array()->size();
        if (!(actor.position[0] >= 0 && actor.position[0] < size[0] && actor.position[1] >= 0 &&
              actor.position[1] < size[1]))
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
    auto structureData = state.centralStructure.store();
    if (!structureData)
        return std::unexpected(std::move(structureData.error()));
    auto protectedIds = json_from_set(state.protectedDungeonIds);
    if (!protectedIds)
        return std::unexpected(std::move(protectedIds.error()));
    JsonObject metadata{{"playerStart", json_from_vec2f(state.playerStart)},
                        {"respawnInWorld", state.respawnInWorld},
                        {"adjustPlayerStart", state.adjustPlayerStart},
                        {"worldTemplate", std::move(*templateData)},
                        {"centralStructure", std::move(*structureData)},
                        {"protectedDungeonIds", std::move(*protectedIds)},
                        {"worldProperties", state.worldProperties},
                        {"spawningEnabled", spawner.active()},
                        {"dungeonIdGravity",
                         [&gravityByDungeon = state.dungeonIdGravity]() {
                             JsonArray gravity;
                             gravity.reserve(gravityByDungeon.size());
                             for (auto const& p : gravityByDungeon)
                                 gravity.push_back(JsonArray{p.first, p.second});
                             return gravity;
                         }()},
                        {"dungeonIdBreathable",
                         [&breathableByDungeon = state.dungeonIdBreathable]() {
                             JsonArray breathable;
                             breathable.reserve(breathableByDungeon.size());
                             for (auto const& p : breathableByDungeon)
                                 breathable.push_back(JsonArray{p.first, p.second});
                             return breathable;
                         }()}};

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
WorldServer::WorldPersistence::signal_region(RectI const& region, bool generatingDungeon) {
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
        for (auto const& sector : sectors) {
            if (auto queued = storage->queue_sector_activation(sector); !queued)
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

namespace {
struct PopulationView {
    Vec2F center;
    Vec2F halfSize;
    Vec2F player;
    Vec2F lead;

    // Squared distance from the sector to the camera rectangle. The final
    // tie-break favours residents close to the player even while panning.
    using Priority = std::tuple<bool, float, float>;
    Priority priority(WorldGeometry const& geometry, RectF const& sector) const {
        auto delta = geometry.diff(sector.center(), center);
        auto extent = halfSize + sector.size() * 0.5f;
        auto gap = [&](Vec2F offset) {
            auto x = std::max(0.f, std::abs(offset[0]) - extent[0]);
            auto y = std::max(0.f, std::abs(offset[1]) - extent[1]);
            return x * x + y * y;
        };
        float now = gap(delta);
        return {now > 0, std::min(now, gap(delta - lead)),
                vmag_squared(geometry.diff(sector.center(), player))};
    }
};
}  // namespace

std::expected<void, StarException> WorldServer::WorldPersistence::update(WorldServer& world) {
    if (auto idle = world.poll_save(); !idle)
        return std::unexpected(std::move(idle.error()));
    auto tick = world.should_run_this_step_(UpdateTiming::StorageTick);
    if (!tick)
        return std::unexpected(std::move(tick.error()));
    if (auto delta = *tick) {
        if (auto result = storage->tick(*delta * world.services().timing.time_step(),
                                        std::cref(world.worldId_));
            !result)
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
    SmallVector<PopulationView, 4> views;
    if (sliced && !pending.empty()) {
        for (auto const& [id, client] : world.replication_.clients) {
            auto window = RectF(client->clientState->window());
            auto player = world.client_player(id);
            if (!player && window.is_empty())
                continue;
            auto position = player ? player->position() : window.center();
            auto lead = player ? player->velocity() * 0.5f : Vec2F{};
            // A stale or extreme velocity must not request remote terrain.
            auto length = vmag(lead);
            if (length > WORLD_SECTOR_SIZE)
                lead *= float(WORLD_SECTOR_SIZE) / length;
            views.push_back({window.is_empty() ? position : window.center(),
                             window.is_empty() ? Vec2F{} : window.size() * 0.5f, position, lead});
        }
    }

    auto const& geometry = world.worldState_.geometry();
    if (*generate) {
        auto limit = world.processing_limit_(ProcessingLimit::StorageGenerate);
        if (!limit)
            return std::unexpected(std::move(limit.error()));

        // Look beyond the ordinary monitoring + activation padding (82 tiles
        // horizontally on vanilla assets). Request at most one known populated
        // sector per viewer, sharing terrain dependencies, TTL and level cap.
        constexpr float PREHEAT = 3.f * WORLD_SECTOR_SIZE;
        for (auto const& view : views) {
            std::optional<Sector> next;
            PopulationView::Priority best;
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
                if (auto queued = storage->queue_sector_activation(*next, true); !queued)
                    return queued;
        }

        WorldStorage::GenerationPriorityPositions predictions;
        if (auto generated = storage->generate_queue(
                *limit,
                [&] {
                    WorldStorage::GenerationPriorityPositions positions;
                    for (auto const& [id, client] : world.replication_.clients) {
                        if (auto player = world.get<Player>(client->clientState->player_id())) {
                            auto position = player->position();
                            positions.push_back(position);
                            auto velocity = player->velocity();
                            // Bias fast travel towards both the next and following sector.
                            // Never extrapolate a teleport from position differences.
                            if (velocity != Vec2F{}) {
                                predictions.push_back(position + velocity * 0.5f);
                                if (vmag_squared(velocity) >= 64.f * 64.f)
                                    predictions.push_back(position + velocity);
                            }
                        }
                    }
                    return positions;
                },
                [&] { return std::move(predictions); }, sliced);
            !generated)
            return generated;
    }

    // Use the saved per-sector lists as the queue, not a second set of
    // resident identities. Rebuild only the runnable order: a sector can
    // unload, be synchronously drained, or come back from a partial save.
    if (pending.empty())
        return {};
    SmallVector<std::pair<PopulationView::Priority, Sector>, 8> runnable;
    for (auto const& [sector, population] : pending) {
        if (!ready(sector) || population.activating)
            continue;
        PopulationView::Priority best{true, std::numeric_limits<float>::max(), 0.f};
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
    auto start = std::chrono::steady_clock::now();
    for (auto const& [priority, sector] : runnable) {
        while (pending.contains(sector) && ready(sector)) {
            if (auto result = world.activate_dungeon_actors_(sector, sliced); !result)
                return result;
            if (sliced && std::chrono::steady_clock::now() - start >= actorBudget)
                return {};
        }
    }
    return {};
}

}  // namespace Star
