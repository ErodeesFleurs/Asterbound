import std;
import star.byte_array;
import star.casting;
import star.format;
import star.game_types;
import star.json;
import star.json_diagnostic;
import star.json_fields;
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

JsonArray WorldServer::Metadata::stored_actors() const {
    JsonArray records;
    for (auto const& [sector, population] : dungeonActors)
        for (auto const& actor : population.waiting)
            records.emplace_back(JsonObject{{"position", json_from_vec2f(actor.position)},
                                            {"npc", actor.npc},
                                            {"variant", actor.variant}});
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
    auto fields =
        read_fields(*metadata, required("playerStart", state.playerStart),
                    required("respawnInWorld", state.respawnInWorld),
                    required("adjustPlayerStart", state.adjustPlayerStart),
                    required("worldTemplate", loadedTemplate,
                             [&](Json const& value) { return WorldTemplate::create(root, value); }),
                    required("centralStructure", state.centralStructure,
                             [](Json const& value) { return WorldStructure::create(value); }),
                    required("protectedDungeonIds", state.protectedDungeonIds,
                             [](Json const& value) {
                                 return json_to_set<
                                     StableHashSet<DungeonId>>(value, json_decode<std::uint64_t>);
                             }),
                    required("worldProperties", state.worldProperties),
                    required("spawningEnabled", spawningEnabled));
    if (!fields)
        return fields;
    spawner.set_active(spawningEnabled);

    // Old worlds already spawned their inhabitants. Never reconstruct a plan
    // from the template: an absent record may also mean the actor was killed.
    auto actors = metadata->get<JsonArray>("dungeonActors", {});
    if (!actors)
        return std::unexpected(std::move(actors.error()));
    for (auto const& record : *actors) {
        DungeonActor actor;
        if (auto decoded =
                read_fields(record, required("position", actor.position),
                            required("npc", actor.npc), required("variant", actor.variant));
            !decoded)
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
    auto result504 = content.get<VersioningDatabase>();
    if (!result504)
        return std::unexpected(std::move(result504.error()));
    auto versioningDatabase = std::move(*result504);

    auto result505 = worldTemplate.store();
    if (!result505)
        return std::unexpected(std::move(result505.error()));
    auto result506 = state.centralStructure.store();
    if (!result506)
        return std::unexpected(std::move(result506.error()));
    auto result507 = json_from_set(state.protectedDungeonIds);
    if (!result507)
        return std::unexpected(std::move(result507.error()));
    JsonObject metadata{{"playerStart", json_from_vec2f(state.playerStart)},
                        {"respawnInWorld", state.respawnInWorld},
                        {"adjustPlayerStart", state.adjustPlayerStart},
                        {"worldTemplate", std::move(*result505)},
                        {"centralStructure", std::move(*result506)},
                        {"protectedDungeonIds", std::move(*result507)},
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
    auto result508 =
        versioningDatabase->make_current_versioned_json("WorldMetadata", Json(std::move(metadata)));
    if (!result508)
        return std::unexpected(std::move(result508.error()));
    if (autosave)
        return storage->request_save(std::move(*result508));
    return storage->set_world_metadata(*result508);
}

std::expected<bool, StarException>
WorldServer::WorldPersistence::signal_region(RectI const& region, bool generatingDungeon) {
    auto result362 = storage->sectors_for_region(region);
    if (!result362)
        return std::unexpected(std::move(result362.error()));
    auto sectors = std::move(*result362);
    if (generatingDungeon) {
        // When generating a dungeon, all sector activations should immediately
        // load whatever is available and make the sector active for writing, but
        // should trigger no generation (for world generation speed).
        for (auto const& sector : sectors) {
            auto result363 = storage->load_sector(sector);
            if (!result363)
                return std::unexpected(std::move(result363.error()));
        }
    } else {
        for (auto const& sector : sectors) {
            auto result364 = storage->queue_sector_activation(sector);
            if (!result364)
                return std::unexpected(std::move(result364.error()));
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
    auto result365 = storage->sectors_for_region(region);
    if (!result365)
        return std::unexpected(std::move(result365.error()));
    for (auto sector : std::move(*result365)) {
        auto result366 = storage->activate_sector(sector);
        if (!result366)
            return std::unexpected(std::move(result366.error()));
    }
    return {};
}

std::expected<bool, StarException>
WorldServer::WorldPersistence::region_active(RectI const& region) {
    auto result367 = storage->sectors_for_region(region);
    if (!result367)
        return std::unexpected(std::move(result367.error()));
    for (auto const& sector : std::move(*result367)) {
        if (!storage->sector_active(sector))
            return false;
    }
    return true;
}

std::expected<void, StarException> WorldServer::WorldPersistence::update(WorldServer& world) {
    if (auto idle = world.poll_save(); !idle)
        return std::unexpected(std::move(idle.error()));
    auto tick = world.should_run_this_step_(UpdateTiming::StorageTick);
    if (!tick)
        return std::unexpected(std::move(tick.error()));
    if (auto delta = *tick) {
        auto result =
            storage->tick(*delta * world.services().timing.time_step(), std::cref(world.worldId_));
        if (!result)
            return result;
    }

    auto generate = world.should_run_this_step_(UpdateTiming::StorageGenerate);
    if (!generate)
        return std::unexpected(std::move(generate.error()));
    if (!*generate)
        return {};
    auto limit = world.processing_limit_(ProcessingLimit::StorageGenerate);
    if (!limit)
        return std::unexpected(std::move(limit.error()));
    WorldStorage::GenerationPriorityPositions predictions;
    return storage->generate_queue(
        *limit,
        [&] {
            WorldStorage::GenerationPriorityPositions positions;
            for (auto const& [id, client] : world.replication_.clients) {
                if (auto player = world.get<Player>(client->clientState->player_id())) {
                    auto position = player->position();
                    positions.push_back(position);
                    auto velocity = player->velocity();
                    // Bias fast travel towards both the next and following sector.
                    // Recompute from the live pose; never extrapolate a teleport
                    // from differences between two player positions.
                    if (velocity != Vec2F{}) {
                        predictions.push_back(position + velocity * 0.5f);
                        if (vmag_squared(velocity) >= 64.f * 64.f)
                            predictions.push_back(position + velocity);
                    }
                }
            }
            return positions;
        },
        [&] { return std::move(predictions); });
}

}  // namespace Star
