import std;
import star.byte_array;
import star.casting;
import star.format;
import star.game_types;
import star.json;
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
        Performance::counter(Performance::Metric::SaveCoalesced, 1);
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

std::expected<void, StarException> WorldServer::WorldPersistence::read_metadata(
    Root& root, ContentSnapshot const& content, Metadata& state,
    std::shared_ptr<WorldTemplate>& loadedTemplate, Spawner& spawner) {
    auto resources = content.snapshot<DungeonDefinitions, VersioningDatabase>();
    if (!resources)
        return std::unexpected(std::move(resources.error()));
    auto const& versioningDatabase = resources->get<VersioningDatabase>().get();

    auto result485 = storage->world_metadata();
    if (!result485)
        return std::unexpected(std::move(result485.error()));
    auto result486 = versioningDatabase.load_versioned_json(std::move(*result485), "WorldMetadata");
    if (!result486)
        return std::unexpected(std::move(result486.error()));
    auto metadata = std::move(*result486);

    auto result487 = metadata.get("playerStart");
    if (!result487)
        return std::unexpected(std::move(result487.error()));
    auto result488 = json_to_vec2f(std::move(*result487));
    if (!result488)
        return std::unexpected(std::move(result488.error()));
    state.playerStart = std::move(*result488);
    auto result489 = metadata.get_bool("respawnInWorld");
    if (!result489)
        return std::unexpected(std::move(result489.error()));
    state.respawnInWorld = std::move(*result489);
    auto result490 = metadata.get_bool("adjustPlayerStart");
    if (!result490)
        return std::unexpected(std::move(result490.error()));
    state.adjustPlayerStart = std::move(*result490);
    auto result491 = metadata.get("worldTemplate");
    if (!result491)
        return std::unexpected(std::move(result491.error()));
    auto worldTemplate = WorldTemplate::create(root, std::move(*result491));
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    loadedTemplate = std::move(*worldTemplate);
    auto result492 = metadata.get("centralStructure");
    if (!result492)
        return std::unexpected(std::move(result492.error()));
    auto result493 = WorldStructure::create(std::move(*result492));
    if (!result493)
        return std::unexpected(std::move(result493.error()));
    state.centralStructure = std::move(*result493);
    auto result494 = metadata.get("protectedDungeonIds");
    if (!result494)
        return std::unexpected(std::move(result494.error()));
    auto result495 =
        json_to_set<StableHashSet<DungeonId>>(std::move(*result494), std::mem_fn(&Json::to_uint));
    if (!result495)
        return std::unexpected(std::move(result495.error()));
    state.protectedDungeonIds = std::move(*result495);
    auto result496 = metadata.get_object("worldProperties");
    if (!result496)
        return std::unexpected(std::move(result496.error()));
    state.worldProperties = std::move(*result496);
    auto result497 = metadata.get_bool("spawningEnabled");
    if (!result497)
        return std::unexpected(std::move(result497.error()));
    spawner.set_active(*result497);

    state.dungeonIdGravity.clear();
    auto result498 = metadata.get_array("dungeonIdGravity");
    if (!result498)
        return std::unexpected(std::move(result498.error()));
    for (auto const& p : std::move(*result498)) {
        auto result499 = p.get_int(0);
        if (!result499)
            return std::unexpected(std::move(result499.error()));
        auto result500 = p.get_float(1);
        if (!result500)
            return std::unexpected(std::move(result500.error()));
        state.dungeonIdGravity.set(std::move(*result499), std::move(*result500));
    }

    state.dungeonIdBreathable.clear();
    auto result501 = metadata.get_array("dungeonIdBreathable");
    if (!result501)
        return std::unexpected(std::move(result501.error()));
    for (auto const& p : std::move(*result501)) {
        auto result502 = p.get_int(0);
        if (!result502)
            return std::unexpected(std::move(result502.error()));
        auto result503 = p.get_bool(1);
        if (!result503)
            return std::unexpected(std::move(result503.error()));
        state.dungeonIdBreathable.set(std::move(*result502), std::move(*result503));
    }
    return {};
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
    Json metadata =
        JsonObject{{"playerStart", json_from_vec2f(state.playerStart)},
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
                   {"dungeonIdBreathable", [&breathableByDungeon = state.dungeonIdBreathable]() {
                        JsonArray breathable;
                        breathable.reserve(breathableByDungeon.size());
                        for (auto const& p : breathableByDungeon)
                            breathable.push_back(JsonArray{p.first, p.second});
                        return breathable;
                    }()}};

    auto result508 = versioningDatabase->make_current_versioned_json("WorldMetadata", metadata);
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
