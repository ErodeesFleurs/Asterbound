import star.json;
import star.json_codec;
import star.xx_hash;
import star.compression;
import star.byte_array;
import star.id_map;
import star.string;
import star.thread;
import star.game_types;
import star.data_stream;
import star.rpc_promise;
import star.io_device;
import star.data_stream_devices;
import star.data_stream_extra;
import std;
import star.set;
import star.ordered_map;
import star.casting;
import star.list;
import star.random;
import star.perlin;
import star.sector_array_2d;
import star.hash;
import star.map;
import star.ref_ptr;
import star.logging;
import star.world_geometry;
import star.entity;
import star.entity_map;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.world_tiles;
import star.container_object;
import star.item;
import star.item_bag;
import star.item_descriptor;
import star.tile_entity;
import star.biome;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.world_services;
import star.world_simulation;
import star.world_scripts;
import star.world;
import star.entity_factory;
import star.simulation_boundary;
import star.world_server;
import star.world_template;
import star.root;
import star.game_test;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.material_types;
import star.material_database;
import star.world_generation;
import star.generation_profile;
import star.actor_movement_controller;
import star.movement_controller;
import star.net_compatibility;
import star.net_packets;
import star.player;
import star.player_factory;
import star.warping;
import star.world_client_state;
import star.wiring;
import star.dungeon_placement;
import star.rect;
import star.object;
import star.object_database;
import star.format;
import star.game_timers;

#include "gtest/gtest.h"

import star.test_world_server;

using namespace Star;

namespace {

const GameTestRegistration SECTOR_UNIQUE_INDEX(
    "WorldStorage", "MergesColdSectorAndPreservesCollidingIdsAcrossMigration",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        Vec2U const size{256, 128};
        Vec2I const original{42, 42}, incoming{48, 42}, shifted{54, 42}, destination{202, 42};
        WorldStorage::Sector const source{1, 1}, neighbor{2, 1}, target{6, 1};
        String const existingId{"world-storage-unique-58850"};
        String const movingId{"world-storage-unique-102228"};
        ASSERT_NE(existingId, movingId);
        ASSERT_EQ(xx_hash32(existingId), xx_hash32(movingId));

        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file) << file.error().what();
        auto world = WorldServer::create(root, size, std::move(*file));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto& background = WorldServerTestAccess::world_storage(**world);
        ASSERT_TRUE(background.load_sector(source));
        ASSERT_TRUE(background.load_sector(target));
        for (auto position : {original, incoming, shifted, destination}) {
            for (int x = -2; x <= 2; ++x) {
                auto floor = (*world)->modify_server_tile(position + Vec2I{x, -1});
                ASSERT_TRUE(floor && *floor);
                (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
                (*floor)->get().update_collision(CollisionKind::Block);
            }
        }

        auto generator = std::make_shared<WorldGenerator>(**world);
        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();
        auto add = [&](WorldStorage& storage, Vec2I position, String const& id) {
            auto chair =
                (*objects)->create_for_placement(**world, "woodenchair", position, Direction::Left,
                                                 JsonObject{{"keepAlive", false},
                                                            {"scripts", JsonArray{}}});
            ASSERT_TRUE(chair) << chair.error().what();
            ASSERT_TRUE(*chair);
            (*chair)->set_unique_id(id);
            auto entityId = storage.entity_map()->reserve_entity_id();
            ASSERT_TRUE(entityId) << entityId.error().what();
            ASSERT_TRUE(generator->init_entity(storage, *entityId, *chair));
            ASSERT_TRUE(storage.entity_map()->add_entity(*chair));
        };
        auto expectPosition = [](WorldStorage& storage, String const& id, Vec2I position) {
            auto found = storage.find_unique_entity(id);
            ASSERT_TRUE(found) << found.error().what();
            EXPECT_EQ(*found, Vec2F(position));
        };

        auto seedFile = File::ephemeral_file(root.random());
        ASSERT_TRUE(seedFile) << seedFile.error().what();
        auto seed =
            WorldStorage::create(WorldServices(root), size, std::move(*seedFile), generator);
        ASSERT_TRUE(seed) << seed.error().what();
        ASSERT_TRUE((*seed)->load_sector(source));
        ASSERT_NO_FATAL_FAILURE(add(**seed, original, existingId));
        auto saved = (*seed)->read_chunks();
        ASSERT_TRUE(saved) << saved.error().what();
        ASSERT_TRUE((*seed)->close());

        DataStreamBuffer keyBuffer;
        ASSERT_TRUE(keyBuffer << std::uint8_t{4} << std::uint16_t{1} << std::uint16_t{1});
        auto memberKey = keyBuffer.take_data();
        auto originalMembers = saved->find(memberKey);
        ASSERT_NE(originalMembers, saved->end());
        ASSERT_TRUE(originalMembers->second);
        HashSet<String> const bothIds{existingId, movingId};
        auto rawMembers = DataStreamBuffer::serialize(bothIds);
        ASSERT_TRUE(rawMembers) << rawMembers.error().what();
        auto alternateMembers = compress(rawMembers->span(), 0);
        ASSERT_TRUE(alternateMembers) << alternateMembers.error().what();

        for (bool alreadyListed : {false, true}) {
            SCOPED_TRACE(alreadyListed);
            // Exercise both a genuine membership addition and a recovery where
            // the member list already names the incoming entity. A different
            // valid zlib encoding makes a needless membership rewrite visible.
            if (alreadyListed)
                originalMembers->second = *alternateMembers;
            auto opened = WorldStorage::create(WorldServices(root), *saved, generator);
            ASSERT_TRUE(opened) << opened.error().what();
            auto& storage = **opened;
            auto close = make_scope_exit([&] { EXPECT_TRUE(storage.close()); });
            ASSERT_TRUE(storage.load_sector(neighbor));
            ASSERT_EQ(storage.sector_load_level(source), SectorLoadLevel::Tiles);
            ASSERT_NO_FATAL_FAILURE(add(storage, incoming, movingId));
            ASSERT_TRUE(storage.tick(0.0f));
            ASSERT_EQ(storage.entity_map()->unique_entity_id(movingId), NULL_ENTITY_ID);
            expectPosition(storage, existingId, original);
            expectPosition(storage, movingId, incoming);
            auto merged = storage.read_chunks();
            ASSERT_TRUE(merged) << merged.error().what();
            auto members = merged->find(memberKey);
            ASSERT_NE(members, merged->end());
            ASSERT_TRUE(members->second);
            auto bytes = decompress(members->second->span());
            ASSERT_TRUE(bytes) << bytes.error().what();
            auto decoded = DataStreamBuffer::deserialize<HashSet<String>>(bytes->span());
            ASSERT_TRUE(decoded) << decoded.error().what();
            EXPECT_EQ(*decoded, bothIds);
            if (alreadyListed)
                EXPECT_EQ(*members->second, *alternateMembers);

            ASSERT_TRUE(storage.load_sector(source));
            auto moving = as<Object>(storage.entity_map()->unique_entity(movingId));
            ASSERT_TRUE(moving);
            ASSERT_TRUE(moving->set_tile_position(shifted));
            ASSERT_TRUE(storage.entity_map()->update_all_entities());
            auto shiftedChunks = storage.read_chunks();
            ASSERT_TRUE(shiftedChunks) << shiftedChunks.error().what();
            auto unchangedMembers = shiftedChunks->find(memberKey);
            ASSERT_NE(unchangedMembers, shiftedChunks->end());
            EXPECT_EQ(unchangedMembers->second, members->second);
            auto shiftedSave = WorldStorage::create(WorldServices(root), *shiftedChunks, generator);
            ASSERT_TRUE(shiftedSave) << shiftedSave.error().what();
            expectPosition(**shiftedSave, movingId, shifted);
            ASSERT_TRUE((*shiftedSave)->close());

            // Save the destination first: the stale source list must not be
            // allowed to remove the newer destination entry from the shared bucket.
            ASSERT_TRUE(storage.load_sector(target));
            ASSERT_TRUE(moving->set_tile_position(destination));
            ASSERT_TRUE(storage.entity_map()->update_all_entities());
            ASSERT_TRUE(storage.set_sector_time_to_live(target, 0.0f));
            ASSERT_TRUE(storage.tick(0.0f));
            ASSERT_TRUE(storage.set_sector_time_to_live(source, 0.0f));
            ASSERT_TRUE(storage.tick(0.0f));
            ASSERT_EQ(storage.entity_map()->unique_entity_id(movingId), NULL_ENTITY_ID);
            expectPosition(storage, existingId, original);
            expectPosition(storage, movingId, destination);

            auto loadedId = storage.load_unique_entity(existingId);
            ASSERT_TRUE(loadedId) << loadedId.error().what();
            ASSERT_NE(*loadedId, NULL_ENTITY_ID);
            auto removed = storage.entity_map()->remove_entity(*loadedId);
            ASSERT_TRUE(removed);
            ASSERT_TRUE(generator->destruct_entity(storage, removed));
            ASSERT_TRUE(storage.set_sector_time_to_live(source, 0.0f));
            ASSERT_TRUE(storage.tick(0.0f));
            auto missing = storage.find_unique_entity(existingId);
            ASSERT_TRUE(missing) << missing.error().what();
            EXPECT_FALSE(*missing);
            expectPosition(storage, movingId, destination);
        }
    });

struct LifecycleSectorPlacement {
    Vec2I position;
    Vec2I marked;
};

std::optional<WorldStorage::Sector>
lifecycle_far_fresh_sector(WorldStorage& storage, List<WorldStorage::Sector> const& occupied,
                           std::optional<WorldStorage::Sector> avoid = std::nullopt) {
    auto tiles = storage.tile_array();
    if (!tiles)
        return std::nullopt;
    auto size = tiles->size();
    auto columns = (size[0] + WORLD_SECTOR_SIZE - 1) / WORLD_SECTOR_SIZE;
    auto rows = (size[1] + WORLD_SECTOR_SIZE - 1) / WORLD_SECTOR_SIZE;
    auto horizontalDistance = [columns](WorldStorage::Sector const& left,
                                        WorldStorage::Sector const& right) {
        auto lx = static_cast<std::uint64_t>(left[0]);
        auto rx = static_cast<std::uint64_t>(right[0]);
        auto dx = lx > rx ? lx - rx : rx - lx;
        return static_cast<unsigned>(
            std::min<std::uint64_t>(dx, static_cast<std::uint64_t>(columns) - dx));
    };
    auto distanceSquared = [&](WorldStorage::Sector const& left,
                               WorldStorage::Sector const& right) {
        auto dx = horizontalDistance(left, right);
        auto ly = static_cast<std::uint64_t>(left[1]);
        auto ry = static_cast<std::uint64_t>(right[1]);
        auto dy = ly > ry ? ly - ry : ry - ly;
        return dx * dx + static_cast<unsigned>(dy * dy);
    };
    std::optional<WorldStorage::Sector> best;
    unsigned bestDistance = 0;
    for (unsigned y = 0; y < rows; ++y) {
        for (unsigned x = 0; x < columns; ++x) {
            WorldStorage::Sector sector{x, y};
            if (std::ranges::find(occupied, sector) != occupied.end())
                continue;
            unsigned nearest = std::numeric_limits<unsigned>::max();
            for (auto const& other : occupied)
                nearest = std::min(nearest, distanceSquared(sector, other));
            if (avoid)
                nearest = std::min(nearest, distanceSquared(sector, *avoid));
            if (!best || nearest > bestDistance) {
                best = sector;
                bestDistance = nearest;
            }
        }
    }
    return best;
}

Vec2I lifecycle_sector_probe(WorldStorage::Sector const& sector) {
    return Vec2I(static_cast<int>(sector[0] * WORLD_SECTOR_SIZE + WORLD_SECTOR_SIZE / 2),
                 static_cast<int>(sector[1] * WORLD_SECTOR_SIZE + WORLD_SECTOR_SIZE / 2));
}

std::expected<unsigned, StarException> lifecycle_generation_sum(WorldStorage& storage) {
    unsigned sum = 0;
    for (auto sector : storage.tile_array()->loaded_sectors()) {
        auto level = storage.sector_generation_level(sector);
        if (!level)
            return std::unexpected(
                StarException("Loaded lifecycle sector is missing its generation level"));
        sum += static_cast<unsigned>(*level);
    }
    return sum;
}

std::expected<LifecycleSectorPlacement, StarException>
populate_lifecycle_sector(Root& root, WorldServer& world, WorldStorage& storage,
                          WorldStorage::Sector sector, String const& uniqueId, MaterialId dirt,
                          MaterialId stone) {
    if (auto loaded = storage.load_sector(sector); !loaded)
        return std::unexpected(std::move(loaded.error()));
    auto region = storage.tile_array()->sector_region(sector);
    Vec2I const position(region.x_min() + 12, region.y_min() + 12);
    auto modify = [&](Vec2I pos, auto&& edit) -> std::expected<void, StarException> {
        auto tile = world.modify_server_tile(pos, false);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            return std::unexpected(StarException("Lifecycle patch tile is not loaded"));
        edit((*tile)->get());
        return {};
    };
    for (int y = -1; y <= 3; ++y) {
        for (int x = -2; x <= 2; ++x) {
            auto changed = modify(position + Vec2I{x, y}, [&](ServerTile& tile) {
                tile.foreground = y < 0 ? stone : EMPTY_MATERIAL_ID;
                tile.background = stone;
                tile.foregroundMod = NO_MOD_ID;
                tile.backgroundMod = NO_MOD_ID;
                tile.foregroundHueShift = 0;
                tile.backgroundHueShift = 0;
                tile.foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
                tile.backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
                tile.dungeonId = NO_DUNGEON_ID;
                tile.rootSource.reset();
                tile.liquid = LiquidStore{};
                tile.update_collision(y < 0 ? CollisionKind::Block : CollisionKind::None);
                tile.update_object_collision(CollisionKind::None);
            });
            if (!changed)
                return std::unexpected(std::move(changed.error()));
        }
    }
    Vec2I const marked = position + Vec2I{2, 1};
    auto markedChange = modify(marked, [&](ServerTile& tile) {
        tile.foreground = dirt;
        tile.background = stone;
        tile.foregroundHueShift = 37;
        tile.backgroundHueShift = 29;
        tile.foregroundColorVariant = 2;
        tile.backgroundColorVariant = 3;
        tile.dungeonId = 77;
        tile.blockBiomeIndex = 1;
        tile.environmentBiomeIndex = 2;
        tile.biomeTransition = true;
        tile.update_collision(CollisionKind::Block);
    });
    if (!markedChange)
        return std::unexpected(std::move(markedChange.error()));
    auto objects = root.content().get<ObjectDatabase>();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    auto chair = (*objects)->create_for_placement(world, "woodenchair", position, Direction::Left,
                                                  JsonObject{{"keepAlive", false},
                                                             {"scripts", JsonArray{}}});
    if (!chair)
        return std::unexpected(std::move(chair.error()));
    if (!*chair)
        return std::unexpected(StarException("Lifecycle chair placement was rejected"));
    (*chair)->set_unique_id(uniqueId);
    if (auto added = world.add_entity(*chair); !added)
        return std::unexpected(std::move(added.error()));
    return LifecycleSectorPlacement{position, marked};
}

std::expected<void, StarException>
verify_lifecycle_sector(WorldStorage& storage, LifecycleSectorPlacement const& placement,
                        String const& uniqueId, MaterialId dirt, MaterialId stone) {
    auto tiles = storage.tile_array();
    if (!tiles)
        return std::unexpected(StarException("Lifecycle storage has no tile array"));
    auto const& marked = tiles->tile(placement.marked);
    if (marked.foreground != dirt || marked.background != stone ||
        marked.foregroundHueShift != 37 || marked.backgroundHueShift != 29 ||
        marked.foregroundColorVariant != 2 || marked.backgroundColorVariant != 3 ||
        marked.dungeonId != 77 || marked.blockBiomeIndex != 1 ||
        marked.environmentBiomeIndex != 2 || !marked.biomeTransition ||
        marked.get_collision() != CollisionKind::Block)
        return std::unexpected(StarException("Lifecycle sector tile state was not preserved"));
    auto const& floor = tiles->tile(placement.position + Vec2I{0, -1});
    if (floor.foreground != stone || floor.background != stone ||
        floor.get_collision() != CollisionKind::Block)
        return std::unexpected(StarException("Lifecycle sector floor state was not preserved"));
    auto entityId = storage.entity_map()->unique_entity_id(uniqueId);
    if (entityId == NULL_ENTITY_ID)
        return std::unexpected(StarException("Lifecycle persistent entity is missing"));
    auto entity = storage.entity_map()->entity(entityId);
    if (!entity)
        return std::unexpected(StarException("Lifecycle persistent entity handle is empty"));
    if (entity->position() != Vec2F(placement.position))
        return std::unexpected(StarException("Lifecycle persistent entity moved"));
    auto id = entity->unique_id();
    if (!id || *id != uniqueId)
        return std::unexpected(StarException("Lifecycle persistent entity identity changed"));
    return {};
}

const GameTestRegistration DUNGEON_ACTOR_LIFECYCLE(
    "WorldGeneration", "DungeonActorScriptsFollowSectorActivationAcrossSaves",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"({
            "type":"sectorresident", "baseType":"villager",
            "scripts":["/resident.lua"], "keepAlive":false
        })"),
                                     File::relative_to(overlay, "resident.npctype")));
        ASSERT_TRUE(File::write_file(String(R"LUA(
            function init()
              local key = config.getParameter("uniqueId", "resident")
              local patrol = config.getParameter("guard", {}).patrolDistance
              if patrol then key = "patrol" .. tostring(math.floor(patrol)) end
              if config.getParameter("merchant", {}).storeRadius == 2 then key = "shop" end
              npc.setUniqueId(key)
              world.setProperty(key, (world.getProperty(key) or 0) + 1)
            end
        )LUA"),
                                     File::relative_to(overlay, "resident.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto path = File::relative_to(*directory, "planet.world");
        auto file = File::create_new_read_write(path);
        ASSERT_TRUE(file);
        Vec2U const size{2048, 2048};
        auto created = WorldServer::create(**root, size, std::move(*file));
        ASSERT_TRUE(created) << created.error().what();
        auto world = std::move(*created);
        auto close = make_scope_exit([&] {
            if (world)
                EXPECT_TRUE(world->close());
        });
        auto& storage = WorldServerTestAccess::world_storage(*world);
        auto sector = lifecycle_far_fresh_sector(storage, storage.tile_array()->loaded_sectors());
        ASSERT_TRUE(sector);
        auto pos = lifecycle_sector_probe(*sector);
        ASSERT_TRUE(storage.load_sector(*sector));
        JsonObject const npc{{"kind", "npc"},
                             {"typeName", "sectorresident"},
                             {"species", "human"},
                             {"seed", 1923}};
        {
            DungeonGeneratorWorld dungeon(*world, true,
                                          DungeonGeneratorWorld::Actors::OnActivation);
            auto wrapped = Vec2F(pos) + Vec2F{float(size[0]), 0};
            auto planned = dungeon.spawn_npc(wrapped, npc);
            ASSERT_TRUE(planned) << planned.error().what();
            auto patrol = npc;
            patrol.set("parameters",
                       JsonObject{{"scriptConfig",
                                   JsonObject{{"guard", JsonObject{{"patrolDistance", 5}}}}}});
            ASSERT_TRUE(dungeon.spawn_npc(Vec2F(pos + Vec2I{1, 0}), patrol));
            auto shop = npc;
            auto tuning = Json::parse_json(R"({"scriptConfig":{
              "noticePlayersRadius":20, "sit":{"searchRadius":8}, "sleep":{"searchRadius":12},
              "merchant":{"storeRadius":2,"categories":{"default":["avianingredients"]},
                          "priceVarianceRange":[0.8,1.2],"numItems":6}
            }})");
            ASSERT_TRUE(tuning);
            shop.set("parameters", *tuning);
            ASSERT_TRUE(dungeon.spawn_npc(Vec2F(pos + Vec2I{2, 0}), shop));
            ASSERT_TRUE(
                dungeon.spawn_npc(Vec2F(pos + Vec2I{3, 0}), JsonObject{{"kind", "monster"},
                                                                       {"typeName", "poptop"},
                                                                       {"seed", 321}}));
            EXPECT_EQ(world->get_property("resident"), Json());
            EXPECT_TRUE(world->entity_ids().empty());
            // A save copied to a profile without the mod still activates the
            // vanilla monster following the now-unknown NPC.
            auto snapshot = world->read_chunks();
            ASSERT_TRUE(snapshot) << snapshot.error().what();
            auto vanilla = WorldServer::create(fixture.root(), *snapshot);
            ASSERT_TRUE(vanilla) << vanilla.error().what();
            auto closeVanilla = make_scope_exit([&] { EXPECT_TRUE((*vanilla)->close()); });
            ASSERT_TRUE((*vanilla)->generate_region(RectI::with_size(pos, {1, 1})));
            auto ids = (*vanilla)->entity_ids();
            ASSERT_EQ(ids.size(), 1u);
            EXPECT_EQ((*vanilla)->entity(ids.front())->entity_type(), EntityType::Monster);
            // A quest-specific brush must be discoverable even in the cold sector.
            auto quest = npc;
            quest.set("parameters",
                      JsonObject{{"scriptConfig", JsonObject{{"uniqueId", "questgiver"}}}});
            auto spawned = dungeon.spawn_npc(Vec2F(pos + Vec2I{-4, 0}), quest);
            ASSERT_TRUE(spawned) << spawned.error().what();
            EXPECT_EQ(world->get_property("questgiver"), Json(1));
            EXPECT_NE(storage.entity_map()->unique_entity_id("questgiver"), NULL_ENTITY_ID);
            auto bespoke = npc;
            bespoke.set("parameters",
                        JsonObject{{"scriptConfig",
                                    JsonObject{{"guard", JsonObject{{"patrolDistance", 3},
                                                                    {"customQuest", true}}}}}});
            ASSERT_TRUE(dungeon.spawn_npc(Vec2F(pos + Vec2I{-2, 0}), bespoke));
            EXPECT_EQ(world->get_property("patrol3"), Json(1));
        }
        auto reopen = [&]() -> std::expected<void, StarException> {
            if (auto synced = world->sync(); !synced)
                return synced;
            if (auto closed = world->close(); !closed)
                return closed;
            world.reset();
            auto saved = File::open(path, IOMode::ReadWrite);
            if (!saved)
                return std::unexpected(std::move(saved.error()));
            auto opened = WorldServer::create(**root, std::move(*saved));
            if (!opened)
                return std::unexpected(std::move(opened.error()));
            world = std::move(*opened);
            return {};
        };
        auto restored = reopen();
        ASSERT_TRUE(restored) << restored.error().what();
        auto& resumed = WorldServerTestAccess::world_storage(*world);
        ASSERT_TRUE(resumed.load_sector(*sector));
        EXPECT_EQ(world->get_property("resident"), Json());
        ASSERT_NE(resumed.entity_map()->unique_entity_id("questgiver"), NULL_ENTITY_ID);
        EXPECT_EQ(world->get_property("patrol5"), Json());
        EXPECT_EQ(world->get_property("shop"), Json());
        ASSERT_TRUE(resumed.queue_sector_activation(*sector));
        ASSERT_TRUE(resumed.queue_sector_activation(*sector));
        auto activated = resumed.generate_queue(std::nullopt);
        ASSERT_TRUE(activated) << activated.error().what();
        ASSERT_TRUE(world->generate_region(RectI::with_size(pos, {1, 1})));
        EXPECT_EQ(world->get_property("resident"), Json(1));
        EXPECT_EQ(world->get_property("patrol5"), Json(1));
        EXPECT_EQ(world->get_property("shop"), Json(1));
        auto resident = resumed.entity_map()->unique_entity_id("resident");
        ASSERT_NE(resident, NULL_ENTITY_ID);
        EXPECT_EQ(world->entity(resident)->position()[0], float(pos[0]));
        auto monsters = [&] {
            return std::ranges::count_if(world->entity_ids(), [&](EntityId id) {
                return world->entity(id)->entity_type() == EntityType::Monster;
            });
        };
        EXPECT_EQ(monsters(), 1);
        ASSERT_TRUE(world->remove_entity(resident, false));
        auto revisited = reopen();
        ASSERT_TRUE(revisited) << revisited.error().what();
        ASSERT_TRUE(world->generate_region(RectI::with_size(pos, {1, 1})));
        EXPECT_EQ(world->get_property("resident"), Json(1));
        EXPECT_EQ(WorldServerTestAccess::world_storage(*world).entity_map()->unique_entity_id(
                      "resident"),
                  NULL_ENTITY_ID);
        EXPECT_EQ(monsters(), 1);
    });

const GameTestRegistration DUNGEON_RESIDENT_FAILURES(
    "WorldGeneration", "BrokenResidentsDoNotBlockPlacementOrSectorActivation",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"({
            "type":"brokenresident", "baseType":"villager", "keepAlive":false,
            "movementParameters":{"walkSpeed":"invalid"}
        })"),
                                     File::relative_to(overlay, "resident.npctype")));
        ASSERT_TRUE(File::write_file(String(R"({
            "type":"brokenmonster", "categories":["brokenmonster"], "parts":[],
            "animation":"resident.animation",
            "baseParameters":{"scripts":[], "scale":1, "metaBoundBox":[0,0,1,1],
              "mouthOffset":[0,0], "feetOffset":[0,0], "statusSettings":{},
              "selfDamagePoly":[[0,0],[1,0],[0,1]]}
        })"),
                                     File::relative_to(overlay, "resident.monstertype")));
        ASSERT_TRUE(File::write_file(String(R"({
            "animatedParts":{"stateTypes":{"movement":{"default":"idle",
              "states":{"idle":{"frames":0,"cycle":1}}}},"parts":{}}
        })"),
                                     File::relative_to(overlay, "resident.animation")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto& storage = WorldServerTestAccess::world_storage(world);
        auto sector = lifecycle_far_fresh_sector(storage, storage.tile_array()->loaded_sectors());
        ASSERT_TRUE(sector);
        auto pos = lifecycle_sector_probe(*sector);
        ASSERT_TRUE(storage.load_sector(*sector));
        JsonObject const npc{{"kind", "npc"},
                             {"species", "human"},
                             {"typeName", "brokenresident"},
                             {"seed", 1923}};
        JsonObject const monster{{"kind", "monster"}, {"typeName", "brokenmonster"}, {"seed", 9}};
        JsonObject const valid{{"kind", "monster"}, {"typeName", "poptop"}, {"seed", 321}};
        DungeonGeneratorWorld live(world, false);
        auto invalid = valid;
        invalid.set("parameters", JsonObject{{"damageTeam", 256}});
        ASSERT_TRUE(live.spawn_npc(Vec2F(pos), invalid));
        auto missing = npc;
        missing.set("typeName", "missing-resident");
        ASSERT_TRUE(live.spawn_npc(Vec2F(pos), missing));
        missing.set("parameters", JsonObject{{"scriptConfig", JsonObject{{"uniqueId", "quest"}}}});
        EXPECT_FALSE(live.spawn_npc(Vec2F(pos), missing));
        ASSERT_TRUE(live.spawn_npc(Vec2F(pos), npc));
        ASSERT_TRUE(live.spawn_npc(Vec2F(pos), monster));
        EXPECT_TRUE(world.entity_ids().empty());

        // Both variants serialize successfully. Their constructors fail only
        // when activation builds the movement controller and the animator.
        DungeonGeneratorWorld deferred(world, true, DungeonGeneratorWorld::Actors::OnActivation);
        WorldGenerator generator(world);
        ASSERT_TRUE(deferred.spawn_npc(Vec2F(pos), npc));
        ASSERT_TRUE(generator.population_pending(*sector));
        ASSERT_TRUE(deferred.spawn_npc(Vec2F(pos + Vec2I{2, 0}), monster));
        auto first = Vec2F(pos + Vec2I{4, 0});
        auto last = Vec2F(pos + Vec2I{6, 0});
        ASSERT_TRUE(deferred.spawn_npc(first, valid));
        ASSERT_TRUE(deferred.spawn_npc(last, valid));
        ASSERT_TRUE(world.entity_ids().empty());
        {
            // Registration failures are not content faults. A retry must
            // resume at the unregistered actor without replaying the prefix.
            auto capacity = limit_entity_ids(world, 500, 500);
            auto cleanup = make_scope_exit([&] {
                for (auto id : world.entity_ids())
                    EXPECT_TRUE(world.remove_entity(id, false));
            });
            auto activation = generator.populate_sector(*sector);
            ASSERT_FALSE(activation);
            ASSERT_TRUE(world.entity(500));
            EXPECT_EQ(world.entity(500)->position(), first);
            EXPECT_TRUE(generator.population_pending(*sector));
        }
        auto activated = world.generate_region(RectI::with_size(pos, {1, 1}));
        ASSERT_TRUE(activated) << activated.error().what();
        EXPECT_FALSE(generator.population_pending(*sector));
        auto ids = world.entity_ids();
        ASSERT_EQ(ids.size(), 1u);
        EXPECT_EQ(world.entity(ids.front())->position(), last);
    });

const GameTestRegistration GENERATION_FEEDBACK("WorldGeneration",
                                               "OverrunsReduceOnlyThisWorldAndRecoverWithSpareTime",
                                               [](GameTest&) {
                                                   using namespace std::chrono_literals;
                                                   WorldServerTestAccess::Persistence busy, quiet;
                                                   busy.generationBudget = quiet.generationBudget =
                                                       6ms;
                                                   busy.observe_tick(22ms, 20ms);
                                                   auto reduced = busy.terrain_allowance(12ms);
                                                   EXPECT_LT(reduced, 6ms);
                                                   EXPECT_GT(reduced, 0us);
                                                   EXPECT_EQ(quiet.terrain_allowance(12ms), 6ms);
                                                   EXPECT_LT(busy.terrain_allowance(2ms), 2ms);
                                                   EXPECT_EQ(busy.terrain_allowance(-1ms), 0us);

                                                   busy.observe_tick(19ms, 20ms);
                                                   EXPECT_EQ(busy.terrain_allowance(12ms), reduced);
                                                   for (int i = 0; i < 32; ++i)
                                                       busy.observe_tick(80ms, 20ms);
                                                   auto floor = busy.terrain_allowance(12ms);
                                                   EXPECT_GT(floor, 0us);
                                                   EXPECT_LT(floor, reduced);
                                                   busy.observe_tick(5ms, 20ms);
                                                   EXPECT_GT(busy.terrain_allowance(12ms), floor);
                                                   EXPECT_LT(busy.terrain_allowance(12ms), 6ms);
                                                   for (int i = 0; i < 32; ++i)
                                                       busy.observe_tick(5ms, 20ms);
                                                   EXPECT_EQ(busy.terrain_allowance(12ms), 6ms);
                                                   EXPECT_EQ(busy.terrain_allowance(2ms), 2ms);
                                               });

const GameTestRegistration
    GENERATION_FEEDBACK_DISABLED("WorldGeneration",
                                 "ReplayAndSynchronousTicksBypassTerrainFeedback", [](GameTest&) {
                                     using namespace std::chrono_literals;
                                     WorldServerTestAccess::Persistence state;
                                     state.generationBudget = 4ms;
                                     state.observe_tick(12ms, 10ms);
                                     auto reduced = state.terrain_allowance(6ms);
                                     ASSERT_LT(reduced, 4ms);

                                     state.asyncGeneration = false;
                                     state.observe_tick(12ms, 10ms);
                                     EXPECT_EQ(state.terrain_allowance(6ms), 4ms);
                                     EXPECT_EQ(state.terrain_allowance(2ms), 2ms);
                                     state.asyncGeneration = true;
                                     EXPECT_EQ(state.terrain_allowance(6ms), reduced);

                                     // WorldReplayAccess temporarily clears the cap, not the async flag.
                                     state.generationBudget = 0us;
                                     state.observe_tick(1ms, 10ms);
                                     EXPECT_EQ(state.terrain_allowance(6ms), 0us);
                                     state.generationBudget = 4ms;
                                     EXPECT_EQ(state.terrain_allowance(6ms), reduced);
                                     state.generationBudget = 1us;
                                     EXPECT_EQ(state.terrain_allowance(6ms), 1us);
                                 });

const GameTestRegistration DUNGEON_ACTOR_SLICES(
    "WorldGeneration", "SharedPopulationBudgetResumesAcrossWarpAndPartialSave",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"({"dungeonActorBudgetUs":1})"),
                                     File::relative_to(overlay, "worldserver.config.patch")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] {
            for (auto client : world.client_ids())
                EXPECT_TRUE(world.remove_client(client));
            EXPECT_TRUE(world.close());
        });
        auto& storage = WorldServerTestAccess::world_storage(world);
        using Sector = WorldStorage::Sector;
        Sector const behind{31, 10}, ahead{33, 10}, seam{63, 10};
        auto region = [](Sector sector) {
            return RectI::with_size(lifecycle_sector_probe(sector), {1, 1});
        };
        {
            DungeonGeneratorWorld dungeon(world, true, DungeonGeneratorWorld::Actors::OnActivation);
            for (auto sector : {behind, ahead, seam}) {
                ASSERT_TRUE(storage.load_sector(sector));
                for (int i = 0; i < (sector == seam ? 1 : 3); ++i) {
                    auto pos = Vec2F(lifecycle_sector_probe(sector) + Vec2I{3 * i, 0});
                    ASSERT_TRUE(dungeon.spawn_npc(pos, JsonObject{{"kind", "monster"},
                                                                  {"typeName", "poptop"},
                                                                  {"seed", 321 + i}}));
                }
                ASSERT_TRUE(storage.queue_sector_activation(sector));
            }
        }
        // Isolate scheduling from the fidelity-dependent terrain level cap.
        ASSERT_TRUE(storage.generate_queue({}, {}, {}, true));
        ASSERT_TRUE(world.entity_ids().empty());
        constexpr ConnectionId FIRST = MIN_CLIENT_CONNECTION_ID, SECOND = FIRST + 1;
        auto join = [&](ConnectionId id, Vec2I camera) {
            ASSERT_EQ(world.add_client(id, SpawnTargetPosition(Vec2F{1024, 1024}), true), true);
            auto state = WorldClientState::create(**root).value();
            state->set_window(RectI::with_center(camera, {12, 12}));
            auto playerId = connection_entity_space(id).value().first;
            if (id == FIRST)
                state->set_player(playerId);
            ASSERT_TRUE(
                world.handle_incoming_packets(id, {std::make_shared<WorldStartAcknowledgePacket>(),
                                                   std::make_shared<WorldClientStateUpdatePacket>(
                                                       state->write_delta().value())}));
            if (id == FIRST) {
                auto player = (*root)->content().get<PlayerFactory>().value()->create().value();
                ASSERT_TRUE(player->finalize_creation());
                player->movement_controller().set_position(Vec2F(camera));
                player->movement_controller().set_velocity({48.f, 0.f});
                ASSERT_TRUE(
                    world.handle_incoming_packets(id,
                                                  {std::make_shared<
                                                      EntityCreatePacket>(EntityType::Player,
                                                                          player->net_store({})
                                                                              .value(),
                                                                          player
                                                                              ->write_net_state(0,
                                                                                                {})
                                                                              .value()
                                                                              .first,
                                                                          playerId)}));
            }
        };
        ASSERT_NO_FATAL_FAILURE(join(FIRST, {1040, 336}));
        ASSERT_NO_FATAL_FAILURE(join(SECOND, {0, 336}));
        auto monsters = [](WorldServer& server) {
            return std::ranges::count_if(server.entity_ids(), [&](EntityId id) {
                return server.entity(id)->entity_type() == EntityType::Monster;
            });
        };
        ASSERT_TRUE(world.update(1.f / 60));
        EXPECT_EQ(monsters(world), 1);
        EXPECT_TRUE(storage.sector_active(seam));  // second observer, across x=0
        ASSERT_TRUE(world.remove_client(SECOND));
        ASSERT_TRUE(world.update(1.f / 60));
        EXPECT_EQ(monsters(world), 2);
        EXPECT_EQ(world.region_active(region(ahead)), false);
        EXPECT_EQ(world.signal_region(region(ahead)), false);
        // Spatial queries also include the player's broad-phase bounds.
        EXPECT_EQ(std::ranges::count_if(world.entity_ids(),
                                        [&](EntityId id) {
                                            auto entity = world.entity(id);
                                            return entity->entity_type() == EntityType::Monster &&
                                                   storage.sector_for_position(
                                                       Vec2I::floor(entity->position())) == ahead;
                                        }),
                  1);
        ASSERT_TRUE(world.remove_client(FIRST));

        auto snapshot = world.read_chunks();
        ASSERT_TRUE(snapshot) << snapshot.error().what();
        auto restored = WorldServer::create(**root, *snapshot);
        ASSERT_TRUE(restored) << restored.error().what();
        auto& resumed = **restored;
        auto closeRestored = make_scope_exit([&] {
            for (auto client : resumed.client_ids())
                EXPECT_TRUE(resumed.remove_client(client));
            EXPECT_TRUE(resumed.close());
        });
        auto& reloaded = WorldServerTestAccess::world_storage(resumed);
        ASSERT_TRUE(reloaded.load_sector(ahead));
        EXPECT_FALSE(reloaded.sector_active(ahead));
        EXPECT_EQ(monsters(resumed), 1);
        ASSERT_TRUE(resumed.generate_region(region(ahead)));
        EXPECT_EQ(resumed.region_active(region(ahead)), true);
        EXPECT_EQ(monsters(resumed), 3);
        ASSERT_TRUE(resumed.generate_region(region(ahead)));
        ASSERT_TRUE(resumed.generate_region(region(seam)));
        EXPECT_EQ(monsters(resumed), 4);
        ASSERT_EQ(resumed.add_client(FIRST,
                                     SpawnTargetPosition(Vec2F(lifecycle_sector_probe(behind))),
                                     true),
                  true);
        EXPECT_TRUE(reloaded.sector_active(behind));
        EXPECT_EQ(monsters(resumed), 7);
    });

const GameTestRegistration DUNGEON_COLD_WIRES(
    "WorldGeneration", "DungeonWiringIsLiveBeforeActorActivation", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto& storage = WorldServerTestAccess::world_storage(world);
        auto sector = lifecycle_far_fresh_sector(storage, storage.tile_array()->loaded_sectors());
        ASSERT_TRUE(sector);
        ASSERT_TRUE(storage.load_sector(*sector));
        auto left = lifecycle_sector_probe(*sector);
        auto right = left + Vec2I{5, 0};
        DungeonGeneratorWorld dungeon(world, true, DungeonGeneratorWorld::Actors::OnActivation);
        for (auto pos : {left, right}) {
            for (int i = -2; i <= 2; ++i) {
                auto floor = world.modify_server_tile(pos + Vec2I{i, -1}, false);
                ASSERT_TRUE(floor && *floor);
                (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
                (*floor)->get().update_collision(CollisionKind::Block);
            }
            JsonObject nodes{{pos == left ? String("outputNodes") : String("inputNodes"),
                              JsonArray{JsonArray{0, 0}}}};
            ASSERT_TRUE(dungeon.place_object(pos, "woodenchair", Direction::Left, nodes));
        }
        ASSERT_TRUE(dungeon.connect_wire_group({left, right}));
        auto objects = world.query<Object>(RectF::with_center(Vec2F(left), {24, 24}));
        ASSERT_TRUE(objects);
        ASSERT_EQ(objects->size(), 2u);
        for (auto const& object : *objects) {
            auto direction =
                object->tile_position() == left ? WireDirection::Output : WireDirection::Input;
            EXPECT_EQ(object->node_connected({direction, 0}), true);
        }
        EXPECT_FALSE(storage.sector_active(*sector));
    });

const GameTestRegistration STORAGE_QUEUE_LIFECYCLE(
    "WorldStorageLifecycle", "RepeatedQueueCoalescesAndGeneratesRealSector", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        auto& storage = WorldServerTestAccess::world_storage(*world);
        auto occupied = storage.tile_array()->loaded_sectors();
        ASSERT_TRUE(storage.unload_all(true)) << "unload startup sectors";
        auto target = lifecycle_far_fresh_sector(storage, occupied);
        auto other = lifecycle_far_fresh_sector(storage, occupied, target);
        ASSERT_TRUE(target) << "No fresh target sector for queue lifecycle";
        ASSERT_TRUE(other) << "No second fresh sector for queue lifecycle";
        EXPECT_FALSE(*target == *other);

        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/worldstorage.config");
        ASSERT_TRUE(config) << config.error().what();
        auto queueLifetime = config->get<float>("generationQueueTimeToLive");
        ASSERT_TRUE(queueLifetime) << queueLifetime.error().what();

        // Re-signalling a queued sector must coalesce without adding a fresh
        // queue entry or renewing the original queue expiry.
        auto otherProbe = lifecycle_sector_probe(*other);
        ASSERT_TRUE(storage.queue_sector_activation(*other));
        for (int repeat = 0; repeat < 3; ++repeat) {
            auto signaled = world->signal_region(RectI::with_size(otherProbe, {1, 1}));
            ASSERT_TRUE(signaled) << signaled.error().what();
            EXPECT_FALSE(*signaled);
        }
        ASSERT_TRUE(storage.tick(*queueLifetime * 0.5f)) << "tick queued sector";
        for (int repeat = 0; repeat < 3; ++repeat) {
            auto signaled = world->signal_region(RectI::with_size(otherProbe, {1, 1}));
            ASSERT_TRUE(signaled) << signaled.error().what();
            EXPECT_FALSE(*signaled);
            ASSERT_TRUE(storage.queue_sector_activation(*other));
        }
        ASSERT_TRUE(storage.tick(*queueLifetime * 0.75f)) << "tick past queue expiry";
        ASSERT_TRUE(storage.generate_queue(std::nullopt));
        EXPECT_FALSE(storage.sector_generation_level(*other));
        EXPECT_FALSE(storage.sector_active(*other));
        ASSERT_TRUE(storage.queue_sector_activation(*other));
        ASSERT_TRUE(storage.generate_queue(std::nullopt));
        ASSERT_TRUE(storage.sector_active(*other));
        auto otherLevel = storage.sector_generation_level(*other);
        ASSERT_TRUE(otherLevel);
        EXPECT_EQ(*otherLevel, SectorGenerationLevel::Complete);

        // A repeated queue for a fresh target must spend exactly one generation
        // level when the queue budget is one, then finish once after re-queuing.
        ASSERT_TRUE(storage.queue_sector_activation(*target));
        for (int repeat = 0; repeat < 3; ++repeat)
            ASSERT_TRUE(storage.queue_sector_activation(*target));
        auto targetProbe = lifecycle_sector_probe(*target);
        for (int repeat = 0; repeat < 2; ++repeat) {
            auto signaled = world->signal_region(RectI::with_size(targetProbe, {1, 1}));
            ASSERT_TRUE(signaled) << signaled.error().what();
            EXPECT_FALSE(*signaled);
        }
        auto before = lifecycle_generation_sum(storage);
        ASSERT_TRUE(before) << before.error().what();
        ASSERT_TRUE(storage.generate_queue(1));
        auto after = lifecycle_generation_sum(storage);
        ASSERT_TRUE(after) << after.error().what();
        EXPECT_EQ(*after, *before + 1u);
        ASSERT_TRUE(storage.queue_sector_activation(*target));
        ASSERT_TRUE(storage.generate_queue(std::nullopt));
        auto targetLevel = storage.sector_generation_level(*target);
        ASSERT_TRUE(targetLevel);
        EXPECT_EQ(*targetLevel, SectorGenerationLevel::Complete);
        EXPECT_TRUE(storage.sector_active(*target));

        // Once active, repeated signals stay active and do not add queued work.
        auto const& targetTile = storage.tile_array()->tile(targetProbe);
        auto originalForeground = targetTile.foreground;
        auto originalBackground = targetTile.background;
        auto originalDungeon = targetTile.dungeonId;
        auto activeLevels = lifecycle_generation_sum(storage);
        ASSERT_TRUE(activeLevels) << activeLevels.error().what();
        for (int repeat = 0; repeat < 3; ++repeat) {
            auto signaled = world->signal_region(RectI::with_size(targetProbe, {1, 1}));
            ASSERT_TRUE(signaled) << signaled.error().what();
            EXPECT_TRUE(*signaled);
            ASSERT_TRUE(storage.queue_sector_activation(*target));
        }
        ASSERT_TRUE(storage.generate_queue(std::nullopt));
        auto activeLevelsAgain = lifecycle_generation_sum(storage);
        ASSERT_TRUE(activeLevelsAgain) << activeLevelsAgain.error().what();
        EXPECT_EQ(*activeLevelsAgain, *activeLevels);
        auto const& targetTileAgain = storage.tile_array()->tile(targetProbe);
        EXPECT_EQ(targetTileAgain.foreground, originalForeground);
        EXPECT_EQ(targetTileAgain.background, originalBackground);
        EXPECT_EQ(targetTileAgain.dungeonId, originalDungeon);

        // Demand both saved sectors through the prefetch path. Restoring a
        // complete sector must not consume the single generation credit.
        ASSERT_TRUE(storage.unload_all(true));
        ASSERT_TRUE(storage.queue_sector_activation(*target));
        ASSERT_TRUE(storage.queue_sector_activation(*other));
        ASSERT_TRUE(storage.generate_queue(1));
        ASSERT_TRUE(storage.sector_active(*target));
        ASSERT_TRUE(storage.sector_active(*other));
        auto const& restored = storage.tile_array()->tile(targetProbe);
        EXPECT_EQ(restored.foreground, originalForeground);
        EXPECT_EQ(restored.background, originalBackground);
        EXPECT_EQ(restored.dungeonId, originalDungeon);
    });

const GameTestRegistration STORAGE_UNLOAD_RELOAD_LIFECYCLE(
    "WorldStorageLifecycle", "UnloadReloadCyclesPreserveTilesAndPersistentEntity",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        ASSERT_TRUE(dirt) << dirt.error().what();
        ASSERT_TRUE(stone) << stone.error().what();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        auto& storage = WorldServerTestAccess::world_storage(*world);
        auto occupied = storage.tile_array()->loaded_sectors();
        ASSERT_TRUE(storage.unload_all(true));
        EXPECT_EQ(storage.entity_map()->size(), 0u);
        auto sector = lifecycle_far_fresh_sector(storage, occupied);
        ASSERT_TRUE(sector) << "No fresh sector for unload/reload lifecycle";
        String const uniqueId{"world-storage-lifecycle-entity"};
        auto placement =
            populate_lifecycle_sector(root, *world, storage, *sector, uniqueId, *dirt, *stone);
        ASSERT_TRUE(placement) << placement.error().what();
        ASSERT_TRUE(verify_lifecycle_sector(storage, *placement, uniqueId, *dirt, *stone))
            << "Initial lifecycle sector state was not established";
        ASSERT_EQ(storage.entity_map()->size(), 1u);

        for (unsigned cycle = 0; cycle < 3; ++cycle) {
            SCOPED_TRACE(cycle);
            ASSERT_TRUE(storage.unload_all(true));
            EXPECT_FALSE(storage.tile_array()->is_sector_loaded(*sector));
            EXPECT_EQ(storage.sector_load_level(*sector), SectorLoadLevel::None);
            EXPECT_EQ(storage.entity_map()->size(), 0u);
            auto indexed = storage.find_unique_entity(uniqueId);
            ASSERT_TRUE(indexed) << indexed.error().what();
            ASSERT_TRUE(*indexed);
            EXPECT_EQ(**indexed, Vec2F(placement->position));
            ASSERT_TRUE(storage.load_sector(*sector));
            EXPECT_TRUE(storage.tile_array()->is_sector_loaded(*sector));
            EXPECT_EQ(storage.sector_load_level(*sector), SectorLoadLevel::Loaded);
            EXPECT_EQ(storage.entity_map()->size(), 1u);
            auto verified = verify_lifecycle_sector(storage, *placement, uniqueId, *dirt, *stone);
            ASSERT_TRUE(verified) << verified.error().what();
        }
    });

const GameTestRegistration MOD_DATA_PERSISTENCE(
    "WorldStorageLifecycle", "ModPagesSurviveReopenWithoutReplacingProperties",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto path = File::relative_to(*directory, "mod-data.world");
        auto file = File::create_new_read_write(path);
        ASSERT_TRUE(file);
        auto created = WorldServer::create(fixture.root(), Vec2U{2048, 2048}, std::move(*file));
        ASSERT_TRUE(created);
        auto world = std::move(*created);
        auto close = make_scope_exit([&] {
            if (world)
                EXPECT_TRUE(world->close());
        });
        String key{"radar:5,9"};
        Json page = JsonObject{{"map", std::string(600000, 'm')}, {"revision", 7}};
        ASSERT_TRUE(world->set_property(key, "public"));
        EXPECT_EQ(world->set_mod_data(key, page), true);
        EXPECT_EQ(world->set_mod_data("radar:6,9", 12), true);
        EXPECT_FALSE(world->set_mod_data("", 1));
        EXPECT_FALSE(world->set_mod_data(String(std::string(513, 'a')), 1));
        EXPECT_EQ(world->set_mod_data(String(std::string(512, 'a')), 2), true);
        String first{"world-storage-unique-58850"}, second{"world-storage-unique-102228"};
        ASSERT_EQ(xx_hash32(first), xx_hash32(second));
        EXPECT_EQ(world->set_mod_data(first, 11), true);
        EXPECT_EQ(world->set_mod_data(second, 22), true);
        EXPECT_EQ(world->set_mod_data(first, {}), true);
        EXPECT_FALSE(world->set_mod_data(key, std::string(8u << 20, 'x')));
        ASSERT_TRUE(world->mod_data(key, {}) == page);
        auto reopen = [&]() {
            ASSERT_TRUE(world->sync());
            ASSERT_TRUE(world->close());
            world.reset();
            auto saved = File::open(path, IOMode::ReadWrite);
            ASSERT_TRUE(saved);
            auto loaded = WorldServer::create(fixture.root(), std::move(*saved));
            ASSERT_TRUE(loaded);
            world = std::move(*loaded);
        };
        ASSERT_NO_FATAL_FAILURE(reopen());
        EXPECT_TRUE(world->mod_data(key, {}) == page);
        EXPECT_EQ(world->mod_data(first, {}), Json());
        EXPECT_EQ(world->mod_data(second, {}), Json(22));
        EXPECT_EQ(world->get_property(key), Json("public"));
        EXPECT_EQ(world->set_mod_data(key, {}), true);
        EXPECT_EQ(world->set_mod_data("radar:6,9", 13), true);
        ASSERT_NO_FATAL_FAILURE(reopen());
        EXPECT_EQ(world->mod_data(key, "absent"), Json("absent"));
        EXPECT_EQ(world->mod_data("radar:6,9", {}), Json(13));
        EXPECT_EQ(world->get_property(key), Json("public"));
    });

const GameTestRegistration STORAGE_SAVE_REOPEN_LIFECYCLE(
    "WorldStorageLifecycle", "SyncCloseAndReopenRestoreTilesAndPersistentEntity",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        ASSERT_TRUE(dirt) << dirt.error().what();
        ASSERT_TRUE(stone) << stone.error().what();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto path = File::relative_to(*directory, "world");
        auto file = File::create_new_read_write(path);
        ASSERT_TRUE(file) << file.error().what();
        Vec2U const size{2048, 2048};
        auto created = WorldServer::create(root, size, std::move(*file));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] {
            if (world)
                EXPECT_TRUE(world->close());
        });
        auto& storage = WorldServerTestAccess::world_storage(*world);
        auto occupied = storage.tile_array()->loaded_sectors();
        ASSERT_TRUE(storage.unload_all(true));
        EXPECT_EQ(storage.entity_map()->size(), 0u);
        auto sector = lifecycle_far_fresh_sector(storage, occupied);
        ASSERT_TRUE(sector) << "No fresh sector for save/reopen lifecycle";
        String const uniqueId{"world-storage-save-reopen-entity"};
        auto placement =
            populate_lifecycle_sector(root, *world, storage, *sector, uniqueId, *dirt, *stone);
        ASSERT_TRUE(placement) << placement.error().what();
        ASSERT_TRUE(verify_lifecycle_sector(storage, *placement, uniqueId, *dirt, *stone))
            << "Initial saved sector state was not established";
        ASSERT_TRUE(world->sync()) << "sync world before reopen";

        ASSERT_TRUE(storage.tile_array()->is_sector_loaded(*sector));
        ASSERT_TRUE(verify_lifecycle_sector(storage, *placement, uniqueId, *dirt, *stone))
            << "sync changed loaded lifecycle sector state";
        ASSERT_TRUE(world->close()) << "close world before reopen";
        world.reset();

        auto reopenedFile = File::open(path, IOMode::ReadWrite);
        ASSERT_TRUE(reopenedFile) << reopenedFile.error().what();
        auto reopened = WorldServer::create(root, std::move(*reopenedFile));
        ASSERT_TRUE(reopened) << reopened.error().what();
        world = std::move(*reopened);
        auto& restored = WorldServerTestAccess::world_storage(*world);
        EXPECT_TRUE(restored.tile_array()->size() == size);
        ASSERT_TRUE(restored.unload_all(true));
        EXPECT_EQ(restored.entity_map()->size(), 0u);
        auto indexed = restored.find_unique_entity(uniqueId);
        ASSERT_TRUE(indexed) << indexed.error().what();
        ASSERT_TRUE(*indexed);
        EXPECT_EQ(**indexed, Vec2F(placement->position));
        ASSERT_TRUE(restored.load_sector(*sector));
        EXPECT_EQ(restored.sector_load_level(*sector), SectorLoadLevel::Loaded);
        EXPECT_EQ(restored.entity_map()->size(), 1u);
        auto verified = verify_lifecycle_sector(restored, *placement, uniqueId, *dirt, *stone);
        ASSERT_TRUE(verified) << verified.error().what();
    });

const GameTestRegistration STORAGE_INVALIDATION_LIFECYCLE(
    "WorldStorageLifecycle", "RepeatedFailureRollsBackOnlyOnceAndPreservesCommittedMetadata",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        WorldServices services(root);
        Vec2U const size{128, 128};
        auto worldFile = File::ephemeral_file(root.random());
        ASSERT_TRUE(worldFile) << worldFile.error().what();
        auto world = WorldServer::create(root, size, std::move(*worldFile));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto generator = std::make_shared<WorldGenerator>(**world);

        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto path = File::relative_to(*directory, "world");
        auto reopen = [&] {
            return File::open(path, IOMode::ReadWrite).and_then([&](auto file) {
                return WorldStorage::create(services, std::move(file), generator);
            });
        };
        VersionedJson metadata{"test", 1, Json("committed"), {}};
        {
            auto file = File::create_new_read_write(path);
            ASSERT_TRUE(file) << file.error().what();
            auto seed = WorldStorage::create(services, size, std::move(*file), generator);
            ASSERT_TRUE(seed) << seed.error().what();
            ASSERT_TRUE((*seed)->set_world_metadata(metadata));
            ASSERT_TRUE((*seed)->close());
        }

        // A valid database with one corrupt tile record fails on demand, not during open.
        DataStreamBuffer key;
        ASSERT_TRUE(key << std::uint8_t{1} << std::uint16_t{1} << std::uint16_t{1});
        WorldChunks corruptTiles{{key.take_data(), ByteArray::from_string("not compressed")}};
        auto corrupt =
            WorldStorage::apply_world_chunks_update_to_file(root.logger(), path, corruptTiles);
        ASSERT_TRUE(corrupt) << corrupt.error().what();
        {
            auto opened = reopen();
            ASSERT_TRUE(opened) << opened.error().what();
            auto& storage = **opened;
            metadata.content = Json("uncommitted");
            ASSERT_TRUE(storage.set_world_metadata(metadata));
            auto staged = storage.world_metadata();
            ASSERT_TRUE(staged) << staged.error().what();
            ASSERT_EQ(staged->content, metadata.content);

            auto first = storage.load_sector({1, 1});
            ASSERT_FALSE(first);
            auto const& cause = first.error().what();
            EXPECT_TRUE(cause.contains("Decompression error")) << cause;
            auto expectFailure = [&](auto const& result) {
                ASSERT_FALSE(result);
                EXPECT_EQ(result.error().what(), cause);
            };
            expectFailure(storage.load_sector({1, 1}));
            expectFailure(storage.sync());
            expectFailure(storage.unload_all(true));
            expectFailure(storage.read_chunks());
            ASSERT_TRUE(storage.close());
        }

        auto restored = reopen();
        ASSERT_TRUE(restored) << restored.error().what();
        auto saved = (*restored)->world_metadata();
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(saved->content, Json("committed"));
        EXPECT_TRUE((*restored)->close());
    });

const GameTestRegistration ENVIRONMENT_EDIT(
    "WorldLayout", "EnvironmentEditInvalidatesWarmBlocksAndRejectsNullBiome",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, Vec2U{128, 128}, std::move(*file));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto worldTemplate = (*world)->world_template();
        Biome biome;
        auto encoded = biome.to_json();
        ASSERT_TRUE(encoded);
        auto cell = [](BiomeIndex block) {
            WorldRegion region;
            region.regionLiquids = {};
            region.blockBiomeIndex = block;
            region.environmentBiomeIndex = 1;
            return region.to_json();
        };
        auto layout =
            WorldLayout::create(root,
                                JsonObject{{"worldSize", JsonArray{128, 128}},
                                           {"biomes", JsonArray{*encoded, *encoded}},
                                           {"terrainSelectors", JsonArray{}},
                                           {"layers",
                                            JsonArray{JsonObject{{"yStart", 0},
                                                                 {"boundaries", JsonArray{40, 80}},
                                                                 {"cells",
                                                                  JsonArray{cell(1), cell(2),
                                                                            cell(0)}}},
                                                      JsonObject{{"yStart", 64},
                                                                 {"boundaries", JsonArray{}},
                                                                 {"cells", JsonArray{cell(1)}}}}},
                                           {"regionBlending", 1},
                                           {"playerStartSearchRegions", JsonArray{}}});
        ASSERT_TRUE(layout) << layout.error().what();
        worldTemplate->set_world_layout(*layout);
        ASSERT_EQ(worldTemplate->environment_biome_index(20, 20), 1);
        ASSERT_TRUE((*world)->set_layer_environment_biome({60, 20}));
        EXPECT_EQ(worldTemplate->environment_biome_index(20, 20), 2);
        EXPECT_EQ(worldTemplate->environment_biome_index(20, 90), 1);
        auto before = (*layout)->to_json();
        ASSERT_TRUE(before);
        EXPECT_FALSE((*world)->set_layer_environment_biome({100, 20}));
        auto after = (*layout)->to_json();
        ASSERT_TRUE(after);
        EXPECT_EQ(*before, *after);
    });

const GameTestRegistration DUNGEON_PLACEMENT_MAP(
    "MicroDungeonPlacement", "AnchorMapsRespectSeamsLayerSemanticsAndInterveningEdits",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto created = WorldServer::create(root, Vec2U{134, 99}, std::move(*file));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto& storage = WorldServerTestAccess::world_storage(world);
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        ASSERT_TRUE(dirt && stone);
        auto chair =
            populate_lifecycle_sector(root, world, storage, {1, 1}, "anchor-chair", *dirt, *stone);
        ASSERT_TRUE(chair) << chair.error().what();
        auto tiles = storage.tile_array();
        Vec2I const last{133, 31};
        for (Vec2I pos :
             {last, Vec2I{0, 31}, Vec2I{31, 32}, Vec2I{32, 32}, Vec2I{5, 31}, Vec2I{133, 98}}) {
            ASSERT_TRUE(storage.load_sector(tiles->sector_for(pos)));
            auto& tile = tiles->modify_tile(pos)->get();
            tile.foreground = pos == last ? *dirt : EMPTY_MATERIAL_ID;
            tile.background = pos == last ? NULL_MATERIAL_ID : *stone;
            tile.dungeonId = pos == last ? 33 : NO_DUNGEON_ID;
        }
        ASSERT_TRUE(world.set_tile_protection(33, true));
        DungeonGeneratorWorld live(world, false);
        {
            DungeonPlacementMap map(world);
            EXPECT_EQ(map.occupied(chair->position, TileLayer::Foreground), true);
            EXPECT_EQ(map.check_open(chair->position, TileLayer::Foreground), true);
            EXPECT_EQ(map.occupied(chair->position, TileLayer::Background), true);
            EXPECT_EQ(map.check_open(last, TileLayer::Background), true);
            EXPECT_TRUE(map.protected_tile({-1, 31}));
            EXPECT_EQ(map.other_dungeon_present({267, 31}), true);
            // Same local column in sectors 4 and 0; interleave row 31, the
            // partial top edge and invalid rows with repeated wrapped probes.
            for (auto pos : {last, Vec2I{5, 31}, Vec2I{-1, 31}, Vec2I{134, 31}, Vec2I{31, 32},
                             Vec2I{32, 32}, Vec2I{-1, 98}, Vec2I{-1, 99}, Vec2I{5, -1}, last}) {
                for (auto layer : {TileLayer::Foreground, TileLayer::Background}) {
                    auto solid = live.check_solid(pos, layer);
                    auto open = live.check_open(pos, layer);
                    auto occupied = world.tile_is_occupied(pos, layer);
                    ASSERT_TRUE(solid && open && occupied);
                    EXPECT_EQ(map.check_solid(pos, layer), *solid);
                    EXPECT_EQ(map.check_open(pos, layer), *open);
                    EXPECT_EQ(map.occupied(pos, layer), *occupied);
                }
                EXPECT_EQ(map.other_dungeon_present(pos), world.dungeon_id(pos) != NO_DUNGEON_ID);
                EXPECT_EQ(map.protected_tile(pos), world.is_tile_protected(pos));
            }
            EXPECT_EQ(map.check_liquid(last), false);
        }
        auto edited = world.modify_server_tile({-1, 31});
        ASSERT_TRUE(edited && *edited);
        (*edited)->get().foreground = EMPTY_MATERIAL_ID;
        (*edited)->get().background = *dirt;
        world.set_tile_protection_enabled(false);
        WorldRegion region;
        region.regionLiquids.oceanLiquid = 1;
        region.regionLiquids.oceanLiquidLevel = 32;
        auto layout =
            WorldLayout::create(root,
                                JsonObject{{"worldSize", JsonArray{134, 99}},
                                           {"biomes", JsonArray{}},
                                           {"terrainSelectors", JsonArray{}},
                                           {"layers",
                                            JsonArray{JsonObject{{"yStart", 0},
                                                                 {"boundaries", JsonArray{}},
                                                                 {"cells",
                                                                  JsonArray{region.to_json()}}}}},
                                           {"regionBlending", 1},
                                           {"playerStartSearchRegions", JsonArray{}}});
        ASSERT_TRUE(layout) << layout.error().what();
        world.world_template()->set_world_layout(*layout);
        {
            DungeonPlacementMap map(world);
            EXPECT_FALSE(map.protected_tile(last));
            EXPECT_EQ(map.other_dungeon_present(last), true);
            EXPECT_EQ(map.check_open(last, TileLayer::Foreground), true);
            EXPECT_EQ(map.check_solid(last, TileLayer::Background), true);
            EXPECT_EQ(map.check_liquid({-1, 31}), true);
            EXPECT_EQ(map.check_liquid(last), true);
            EXPECT_EQ(map.check_liquid({133, 32}), false);
        }
        world.set_tile_protection_enabled(true);
        ASSERT_TRUE(live.set_dungeon_id_at(last, NO_DUNGEON_ID));
        DungeonPlacementMap after(world);
        EXPECT_EQ(after.other_dungeon_present({-1, 31}), false);
        EXPECT_FALSE(after.protected_tile(last));
    });

const GameTestRegistration FINALIZE_BIOME_LAYERS(
    "WorldGeneration", "FinalizeKeepsPaintedCollisionAndUsesTheLocalGrassHue",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto grass = (*materials)->mod_id("grass");
        ASSERT_TRUE(dirt && grass);
        Biome biome;
        biome.mainBlock = *dirt;
        biome.materialHueShift = 37;
        biome.surfacePlaceables.grassMod = *grass;
        biome.surfacePlaceables.grassModDensity = 1.0f;
        auto biomeJson = biome.to_json();
        ASSERT_TRUE(biomeJson);
        auto layout =
            WorldLayout::create(root, JsonObject{{"worldSize", JsonArray{128, 128}},
                                                 {"biomes", JsonArray{*biomeJson}},
                                                 {"terrainSelectors", JsonArray{}},
                                                 {"layers", JsonArray{}},
                                                 {"regionBlending", 1},
                                                 {"playerStartSearchRegions", JsonArray{}}});
        ASSERT_TRUE(layout);
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, Vec2U{128, 128}, std::move(*file));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto& storage = WorldServerTestAccess::world_storage(**world);
        WorldGenerator generator(**world);
        Vec2I const pos{42, 42};
        auto tiles = storage.tile_array();
        auto sector = tiles->sector_for(pos);
        ASSERT_TRUE(storage.load_sector(sector));
        ASSERT_TRUE(
            generator.generate_sector_level(storage, sector, SectorGenerationLevel::BaseTiles));
        (*world)->world_template()->set_world_layout(*layout);
        auto wasFloating = storage.floating_dungeon_world();
        auto restore = make_scope_exit([&] { storage.set_floating_dungeon_world(wasFloating); });
        for (bool floating : {false, true}) {
            SCOPED_TRACE(floating);
            storage.set_floating_dungeon_world(floating);
            auto& tile = tiles->modify_tile(pos)->get();
            tile.blockBiomeIndex = 1;
            tile.foreground = BIOME_MATERIAL_ID;
            tile.background = EMPTY_MATERIAL_ID;
            tile.foregroundMod = BIOME_MOD_ID;
            tile.foregroundModHueShift = 0;
            tile.collision = CollisionKind::Platform;
            auto& above = tiles->modify_tile(pos + Vec2I{0, 1})->get();
            above.foreground = above.background = EMPTY_MATERIAL_ID;
            auto result =
                generator.generate_sector_level(storage, sector, SectorGenerationLevel::Finalize);
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(tile.foreground, *dirt);
            EXPECT_EQ(tile.foregroundHueShift, 37);
            EXPECT_EQ(tile.foregroundMod, *grass);
            EXPECT_EQ(tile.foregroundModHueShift, 37);
            EXPECT_EQ(tile.collision, CollisionKind::Platform);
        }
    });

const GameTestRegistration CLIPPED_BASE_WAVE(
    "WorldGeneration", "BaseWavesSkipPaddingAndReuseOnlyFreshRuns", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, Vec2U{131, 133}, std::move(*file));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto& storage = WorldServerTestAccess::world_storage(**world);
        WorldGenerator generator(**world);
        std::array<WorldStorage::Sector, 2> wave{{{3, 4}, {4, 4}}};
        for (auto sector : wave)
            ASSERT_TRUE(storage.load_sector(sector));
        auto& edge = storage.tile_array()->sector_array(wave[1])->get();
        auto& neighbor = storage.tile_array()->sector_array(wave[0])->get();
        for (auto& tile : edge.elements)
            tile.blockBiomeIndex = 250;
        neighbor(31, 4).blockBiomeIndex = 250;
        neighbor(31, 5).blockBiomeIndex = 250;
        ASSERT_TRUE(generator.generate_base_wave(storage, wave));
        EXPECT_EQ(neighbor(31, 4).blockBiomeIndex, NULL_BIOME_INDEX);
        EXPECT_EQ(neighbor(31, 5).blockBiomeIndex, 250);
        for (int x = 0; x < 4; ++x)
            for (int y = 0; y < 6; ++y)
                EXPECT_EQ(edge(x, y).blockBiomeIndex, x < 3 && y < 5 ? NULL_BIOME_INDEX : 250);

        edge(2, 4).blockBiomeIndex = 251;
        for (int y = 0; y < 5; ++y) {
            auto& tile = edge(2, y);
            tile.foreground = STRUCTURE_MATERIAL_ID;
            tile.background = EMPTY_MATERIAL_ID;
            tile.liquid = LiquidStore::endless(1, 7.0f);
            tile.dungeonId = y == 2 ? 47 : NO_DUNGEON_ID;
        }
        ASSERT_TRUE(
            generator.generate_sector_level(storage, wave[1], SectorGenerationLevel::BaseTiles));
        for (int y = 0; y < 5; ++y)
            EXPECT_EQ(edge(2, y).liquid.source, y == 2);
        EXPECT_EQ(edge(2, 4).blockBiomeIndex, NULL_BIOME_INDEX);
        EXPECT_EQ(edge(2, 4).foreground, STRUCTURE_MATERIAL_ID);
        EXPECT_EQ(edge(2, 5).blockBiomeIndex, 250);
    });

const GameTestRegistration PARALLEL_BASE_TILES_PURE_PRECOMPUTE(
    "WorldGeneration", "ParallelBaseTilesFailureKeepsTilesAndRetrySucceeds", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        Biome biome;
        biome.mainBlock = *dirt;
        auto biomeJson = biome.to_json();
        ASSERT_TRUE(biomeJson) << biomeJson.error().what();

        auto parameters = [] {
            return JsonObject{{"worldWidth", 128},
                              {"baseHeight", 64},
                              {"seed", 42},
                              {"commonality", 1.0f}};
        };
        auto selector = [&](String type, JsonObject config) {
            return JsonObject{{"type", std::move(type)},
                              {"config", std::move(config)},
                              {"parameters", parameters()}};
        };
        JsonArray selectors;
        selectors.push_back(selector("constant", JsonObject{{"value", 1.0f}}));
        selectors.push_back(selector("perlin", JsonObject{{"function", "uninitialized"},
                                                          {"octaves", 1},
                                                          {"freq", 1},
                                                          {"amp", 1}}));

        auto region = [](TerrainSelectorIndex index) {
            WorldRegion value;
            value.regionLiquids = {};
            value.terrainSelectorIndex = index;
            value.blockBiomeIndex = 1;
            value.environmentBiomeIndex = 1;
            return value.to_json();
        };
        auto layoutStore = [&](bool failing) {
            JsonArray boundaries;
            JsonArray cells;
            if (failing) {
                boundaries.push_back(60);
                cells = JsonArray{region(1), region(2)};
            } else {
                cells.push_back(region(1));
            }
            return JsonObject{{"worldSize", JsonArray{128, 128}},
                              {"biomes", JsonArray{*biomeJson}},
                              {"terrainSelectors", selectors},
                              {"layers", JsonArray{JsonObject{{"yStart", 0},
                                                              {"boundaries", std::move(boundaries)},
                                                              {"cells", std::move(cells)}}}},
                              {"regionBlending", 1},
                              {"playerStartSearchRegions", JsonArray{}}};
        };

        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file) << file.error().what();
        auto world = WorldServer::create(root, Vec2U{128, 128}, std::move(*file));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto& storage = WorldServerTestAccess::world_storage(**world);
        WorldGenerator generator(**world);
        WorldStorage::Sector const sector{1, 1};
        ASSERT_TRUE(storage.load_sector(sector));
        auto tileArray = storage.tile_array();
        Vec2I const probe{40, 40};
        auto& tile = tileArray->modify_tile(probe)->get();
        tile.blockBiomeIndex = 250;
        tile.environmentBiomeIndex = 250;
        tile.biomeTransition = true;
        tile.foreground = *dirt;
        tile.background = *dirt;

        // Start with an ungenerated column, not air prepared by the blank
        // world at spawn. A painted pool must interrupt the vertical rock run.
        Vec2I const pool{43, 47};
        for (int y = 32; y < 64; ++y) {
            auto& blank = tileArray->modify_tile({pool.x(), y})->get();
            blank.foreground = NULL_MATERIAL_ID;
            blank.background = NULL_MATERIAL_ID;
        }
        auto& painted = tileArray->modify_tile(pool)->get();
        painted.foreground = EMPTY_MATERIAL_ID;
        painted.background = EMPTY_MATERIAL_ID;
        painted.dungeonId = 47;
        painted.liquid = LiquidStore::endless(1, 7.0f);
        auto failingLayout = WorldLayout::create(root, layoutStore(true));
        ASSERT_TRUE(failingLayout) << failingLayout.error().what();
        (*world)->world_template()->set_world_layout(std::move(*failingLayout));
        // The second sector straddles the invalid selector. A successful
        // sibling must not commit its runs before the whole wave joins.
        WorldStorage::Sector const sibling{0, 1};
        ASSERT_TRUE(storage.load_sector(sibling));
        Vec2I const sentinel{20, 44};
        tileArray->modify_tile(sentinel)->get().blockBiomeIndex = 251;
        std::array const wave{sibling, sector};
        // A failed speculative sample must not publish its successful prefix
        // or invalidate the world before the authoritative retry below.
        std::array const failingKeys{sector};
        auto publication = root.assets_generation();
        ASSERT_TRUE(generator.plan_sectors(storage, failingKeys, publication));
        auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        auto outcome = WorldGeneratorFacade::BasePlan::Pending;
        while (outcome == WorldGeneratorFacade::BasePlan::Pending &&
               std::chrono::steady_clock::now() < until) {
            outcome = generator.consume_plan(storage, sector, publication, true);
            std::this_thread::yield();
        }
        EXPECT_EQ(outcome, WorldGeneratorFacade::BasePlan::Miss);
        EXPECT_EQ(tileArray->tile(probe).blockBiomeIndex, 250);
        EXPECT_EQ(tileArray->tile(pool).liquid.pressure, 7.0f);
        auto failedWave = generator.generate_base_wave(storage, wave);
        ASSERT_FALSE(failedWave);
        EXPECT_TRUE(failedWave.error().is<PerlinException>());
        EXPECT_EQ(tileArray->tile(sentinel).blockBiomeIndex, 251);
        EXPECT_EQ(tileArray->tile(probe).blockBiomeIndex, 250);
        auto failed =
            generator.generate_sector_level(storage, sector, SectorGenerationLevel::BaseTiles);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<PerlinException>());
        auto const& unchanged = tileArray->tile(probe);
        EXPECT_EQ(unchanged.blockBiomeIndex, 250);
        EXPECT_EQ(unchanged.environmentBiomeIndex, 250);
        EXPECT_TRUE(unchanged.biomeTransition);
        EXPECT_EQ(unchanged.foreground, *dirt);
        EXPECT_EQ(unchanged.background, *dirt);

        auto validLayout = WorldLayout::create(root, layoutStore(false));
        ASSERT_TRUE(validLayout) << validLayout.error().what();
        (*world)->world_template()->set_world_layout(std::move(*validLayout));
        auto prepared = generator.generate_base_wave(storage, wave);
        ASSERT_TRUE(prepared) << prepared.error().what();
        EXPECT_EQ(tileArray->tile(sentinel).blockBiomeIndex, 1);
        EXPECT_EQ(tileArray->tile(probe).blockBiomeIndex, 1);
        EXPECT_EQ(tileArray->tile(pool).foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(tileArray->tile(pool).background, EMPTY_MATERIAL_ID);
        EXPECT_TRUE(tileArray->tile(pool).liquid.source);
        EXPECT_EQ(tileArray->tile(pool).liquid.pressure, 7.0f);
        for (int dy : {-1, 1}) {
            auto const& neighbor = tileArray->tile(pool + Vec2I{0, dy});
            EXPECT_EQ(neighbor.foreground, *dirt);
            EXPECT_EQ(neighbor.background, *dirt);
            EXPECT_FALSE(neighbor.liquid.source);
        }
        // A layout replacement must discard hints, even though this sector
        // and all loaded tile addresses remain the same.
        auto replacement = WorldLayout::create(root, layoutStore(false));
        ASSERT_TRUE(replacement);
        (*world)->world_template()->set_world_layout(std::move(*replacement));
        generation::gProfile.emplace();
        auto stopProfile = make_scope_exit([] { generation::gProfile.reset(); });
        ASSERT_TRUE(
            generator.generate_sector_level(storage, sector, SectorGenerationLevel::MicroDungeons));
        auto finalized =
            generator.generate_sector_level(storage, sector, SectorGenerationLevel::Finalize);
        ASSERT_TRUE(finalized) << finalized.error().what();
        EXPECT_EQ(generation::gProfile->microHits, 0u);
        EXPECT_EQ(generation::gProfile->decorationHits, 0u);
        EXPECT_EQ(tileArray->tile(probe).foreground, *dirt);
        EXPECT_EQ(tileArray->tile(probe).background, *dirt);
    });

const GameTestRegistration MICRO_DUNGEON_SECTOR_CROSSINGS(
    "MicroDungeonPlacement", "WholeBuildingsAndLootSurviveEitherSectorOrderAndReload",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto put = [&](String const& name, String const& text) {
            return File::write_file(text, File::relative_to(overlay, name));
        };
        // Keep the spawn search away from the three cold sites, including x=0.
        ASSERT_TRUE(put("worldserver.config.patch", R"({
            "playerStartRegionMaximumTries":0, "playerStartInitialGenRadius":1
        })"));
        ASSERT_TRUE(put("crossing.dungeon", R"({
            "metadata":{"name":"asterboundTestCrossing","species":"generic","anchor":["house"]},
            "parts":[{"name":"house","rules":[],"def":["tmx","crossing.json"]}]
        })"));
        // A solid floor and air directly above it admit only the true surface.
        // The chest is two columns right of the anchor, in the other sector.
        ASSERT_TRUE(put("crossing.json", R"({
            "width":9,"height":3,"tilewidth":8,"tileheight":8,
            "tilesets":[{"source":"/crossing-tiles.json","firstgid":1}],
            "layers":[{"type":"tilelayer","name":"front","width":9,"height":3,
                       "data":[2,2,2,2,2,2,2,2,2,
                               2,2,2,2,2,2,3,2,2,
                               1,1,1,1,1,1,1,1,1]}]
        })"));
        ASSERT_TRUE(put("crossing-tiles.json", R"({
            "tilecount":3,"tileproperties":{
                "0":{"front":"cobblestone","back":"cobblestone","worldGenMustContainSolid":""},
                "1":{"back":"cobblestone","worldGenMustContainAir":""},
                "2":{"back":"cobblestone","worldGenMustContainAir":"","object":"woodenchest",
                     "parameters":"{\"scripts\":[],\"initialItems\":[\"plantfibre\"]}"}
            }
        })"));

        auto isolated = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        ASSERT_TRUE(dirt && stone);

        constexpr int WIDTH = 768, HEIGHT = 1024, Y = 144;
        auto distribution =
            BiomeItemDistribution::create(root,
                                          JsonObject{{"type", "microdungeon"},
                                                     {"microdungeons",
                                                      JsonArray{"asterboundTestCrossing"}},
                                                     {"distribution",
                                                      JsonObject{{"type", "periodic"},
                                                                 {"modulus", 256}}}},
                                          42);
        ASSERT_TRUE(distribution) << distribution.error().what();
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto periodic = distribution->to_json()
                            .and_then([](Json const& json) { return json.set("modulusOffset", 1); })
                            .and_then([&](Json const& json) {
                                return BiomeItemDistribution::create(**assets, json);
                            });
        ASSERT_TRUE(periodic) << periodic.error().what();
        Biome biome;
        biome.mainBlock = *dirt;
        // Two independent distributions select the very same footprint. The
        // second must see the first draw on both sides of the seam, not the
        // free cells cached while searching for the first house.
        biome.surfacePlaceables.itemDistributions.push_back(*periodic);
        biome.surfacePlaceables.itemDistributions.push_back(std::move(*periodic));
        auto stored = biome.to_json();
        ASSERT_TRUE(stored) << stored.error().what();
        WorldRegion region;
        region.terrainSelectorIndex = region.blockBiomeIndex = region.environmentBiomeIndex = 1;
        region.regionLiquids = {};
        JsonObject terrain{{"type", "flatSurface"},
                           {"config", JsonObject{}},
                           {"parameters", JsonObject{{"worldWidth", WIDTH},
                                                     {"baseHeight", Y},
                                                     {"seed", 42},
                                                     {"commonality", 1}}}};
        JsonObject layer{{"yStart", 0},
                         {"boundaries", JsonArray{}},
                         {"cells", JsonArray{region.to_json()}}};
        auto layout =
            WorldLayout::create(root,
                                JsonObject{{"worldSize", JsonArray{WIDTH, HEIGHT}},
                                           {"biomes", JsonArray{std::move(*stored)}},
                                           {"terrainSelectors", JsonArray{std::move(terrain)}},
                                           {"layers", JsonArray{std::move(layer)}},
                                           {"regionBlending", 1},
                                           {"playerStartSearchRegions", JsonArray{}}});
        ASSERT_TRUE(layout) << layout.error().what();

        // The third candidate overlaps a player's background block at its far right.
        // It still satisfies every foreground placement rule.
        Vec2I const construction{258, Y + 1};
        auto verify = [&](WorldServer& world, bool collectLoot) {
            auto const& tiles = *WorldServerTestAccess::world_storage(world).tile_array();
            for (int anchor : {255, 511, WIDTH - 1}) {
                SCOPED_TRACE(anchor);
                for (int dx = -4; dx <= 4; ++dx) {
                    int x = (anchor + dx) % WIDTH;
                    SCOPED_TRACE(x);
                    EXPECT_EQ(tiles.tile({x, Y - 2}).foreground, *dirt);
                    for (int y = Y - 1; y <= Y + 1; ++y) {
                        SCOPED_TRACE(y);
                        Vec2I pos{x, y};
                        auto const& tile = tiles.tile(pos);
                        if (anchor == 255) {
                            EXPECT_EQ(tile.dungeonId, pos == construction ? CONSTRUCTION_DUNGEON_ID
                                                                          : NO_DUNGEON_ID);
                            EXPECT_EQ(tile.foreground, y < Y ? *dirt : EMPTY_MATERIAL_ID);
                            EXPECT_NE(tile.background, *stone);
                        } else {
                            EXPECT_EQ(tile.dungeonId, BIOME_MICRO_DUNGEON_ID);
                            EXPECT_EQ(tile.background, *stone);
                            EXPECT_EQ(tile.foreground, y < Y ? *stone : EMPTY_MATERIAL_ID);
                            if (y < Y)
                                EXPECT_EQ(tile.get_collision(), CollisionKind::Block);
                        }
                    }
                }
            }
            EXPECT_EQ(tiles.tile(construction).background, *dirt);
            Set<Vec2I> expected{{513, Y}, {1, Y}};
            for (auto id : world.entity_ids()) {
                auto chest = as<ContainerObject>(world.entity(id));
                if (!chest)
                    continue;
                ASSERT_EQ(chest->config()->name, String("woodenchest"));
                ASSERT_EQ(expected.erase(chest->tile_position()), 1u);
                auto const& slots = chest->item_bag()->items();
                ASSERT_FALSE(slots.empty());
                if (collectLoot) {
                    ASSERT_TRUE(slots[0]);
                    EXPECT_EQ(slots[0]->name(), String("plantfibre"));
                    ASSERT_TRUE(chest->consume_items(0, 1));
                }
                EXPECT_FALSE(slots[0]) << "A looted chest must not be refilled or replaced";
            }
            EXPECT_TRUE(expected.empty());
        };

        for (bool neighborFirst : {false, true}) {
            SCOPED_TRACE(neighborFirst);
            auto planet = WorldTemplate::create(root, Vec2U{WIDTH, HEIGHT});
            ASSERT_TRUE(planet) << planet.error().what();
            (*planet)->set_world_layout(*layout);
            auto file = File::ephemeral_file(root.random());
            ASSERT_TRUE(file) << file.error().what();
            auto created = WorldServer::create(root, *planet, std::move(*file));
            ASSERT_TRUE(created) << created.error().what();
            auto& world = **created;
            auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
            auto& storage = WorldServerTestAccess::world_storage(world);
            auto side = [=](WorldStorage& store, int boundary, bool right) {
                return store.tile_array()->sector_for({right ? boundary % WIDTH : boundary - 1, Y});
            };
            auto seam = side(storage, WIDTH, neighborFirst);
            ASSERT_TRUE(storage.queue_sector_activation(seam));
            ASSERT_TRUE(storage.generate_queue(1));
            ASSERT_FALSE(storage.sector_active(seam));
            for (int slice = 0; slice < 128 && !storage.sector_active(seam); ++slice) {
                auto advanced = storage.generate_queue(1);
                ASSERT_TRUE(advanced) << advanced.error().what();
            }
            ASSERT_TRUE(storage.sector_active(seam));
            generation::gProfile.emplace();
            auto stopProfile = make_scope_exit([] { generation::gProfile.reset(); });
            auto middle = side(storage, 512, neighborFirst);
            ASSERT_TRUE(storage.queue_sector_activation(middle));
            ASSERT_TRUE(storage.generate_queue(0));
            EXPECT_EQ(generation::gProfile->baseTiles, 0u);
            // A cold owner consumes two levels. Two more siblings each get
            // base + micro; the owner must not seal or finalize yet.
            ASSERT_TRUE(storage.generate_queue(6));
            EXPECT_EQ(storage.sector_generation_level(middle),
                      SectorGenerationLevel::MicroDungeons);
            EXPECT_EQ(generation::gProfile->waveSectors, 2u);
            EXPECT_EQ(generation::gProfile->microHits, 2u);
            ASSERT_TRUE(storage.generate_queue(std::nullopt));
            ASSERT_TRUE(storage.sector_active(middle));
            ASSERT_TRUE(storage.load_sector(side(storage, 256, true)));
            auto block = world.modify_server_tile(construction, false);
            ASSERT_TRUE(block && *block);
            (*block)->get().background = *dirt;
            (*block)->get().dungeonId = CONSTRUCTION_DUNGEON_ID;
            if (!neighborFirst) {
                // Both natural trials hit the protected block. An expired
                // slice must stop after the first rejection, then resume at
                // the second without repeating the first or painting a house.
                WorldGenerator generator(world);
                std::array pair{side(storage, 256, false), side(storage, 256, true)};
                ASSERT_TRUE(storage.load_sector(pair.front()));
                ASSERT_TRUE(generator.generate_base_wave(storage, pair));
                auto deadline = generation::Clock::time_point::min();
                auto first = generator.advance_micro_dungeons(storage, pair.front(), deadline);
                ASSERT_TRUE(first) << first.error().what();
                EXPECT_FALSE(*first);
                EXPECT_EQ(storage.tile_array()->tile(construction).background, *dirt);
                auto second = generator.advance_micro_dungeons(storage, pair.front(), deadline);
                ASSERT_TRUE(second) << second.error().what();
                EXPECT_TRUE(*second);
                EXPECT_EQ(storage.tile_array()->tile(construction).dungeonId,
                          CONSTRUCTION_DUNGEON_ID);
            }
            ASSERT_TRUE(storage.activate_sector(side(storage, 256, neighborFirst)));
            // Do not explicitly activate the opposite halves until after saving.
            ASSERT_NO_FATAL_FAILURE(verify(world, true));
            auto snapshot = world.read_chunks();
            ASSERT_TRUE(snapshot) << snapshot.error().what();
            auto restored = WorldServer::create(root, *snapshot);
            ASSERT_TRUE(restored) << restored.error().what();
            auto closeRestored = make_scope_exit([&] { EXPECT_TRUE((*restored)->close()); });
            auto& resumed = WorldServerTestAccess::world_storage(**restored);
            for (int boundary : {256, 512, WIDTH}) {
                ASSERT_TRUE(resumed.activate_sector(side(resumed, boundary, !neighborFirst)));
                ASSERT_TRUE(resumed.activate_sector(side(resumed, boundary, neighborFirst)));
            }
            ASSERT_NO_FATAL_FAILURE(verify(**restored, false));
        }
    });

class MicroDungeonFlushObserver : public LogSink {
public:
    std::expected<void, StarException> log(std::string_view message, LogLevel level) override {
        if (level == LogLevel::Debug && message == "Flushing dungeon into the worldgen.") {
            ++draws;
            if (draws == notifyDraw)
                return onDraw();
        }
        return {};
    }

    unsigned draws = 0;
    unsigned notifyDraw = 3;
    std::function<std::expected<void, StarException>()> onDraw;
};

template <typename Result>
concept placement_test_result =
    std::same_as<Result, std::expected<typename Result::value_type, StarException>>;

const GameTestRegistration MICRO_DUNGEON_RETRY(
    "MicroDungeonPlacement", "DrawAndTileCursorsSurviveReentrantQueueGrowthAndCompaction",
    [](GameTest& fixture) {
        auto checked = [&](placement_test_result auto const& result, std::string_view label,
                           std::source_location at = std::source_location::current()) {
            return result ||
                   fixture.check(false, std::format("{}: {}", label, result.error().what()), at);
        };
        auto directory = File::temporary_directory(fixture.root().random());
        if (!checked(directory, "create temporary test directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(static_cast<bool>(File::remove_all(*directory)), "remove test directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!checked(File::create_directory(overlay), "create asset overlay"))
            return;
        auto writeAsset = [&](String const& name, String const& text) {
            return File::write_file(text, File::relative_to(overlay, name));
        };
        if (!checked(writeAsset("micro-retry.dungeon", R"({
      "metadata":{"name":"asterboundTestMicroRetry","species":"generic","anchor":["anchor"]},
      "parts":[{"name":"anchor","rules":[],"def":["tmx","micro-retry.json"]}]
    })"),
                     "write dungeon definition"))
            return;
        if (!checked(writeAsset("micro-retry.json", R"({
      "width":3,"height":1,"tilewidth":8,"tileheight":8,"tilesets":[{"source":"/micro-retry-tiles.json","firstgid":1}],
      "layers":[{"type":"tilelayer","name":"front","width":3,"height":1,"data":[1,1,1]}]
    })"),
                     "write dungeon map"))
            return;
        if (!checked(writeAsset("micro-retry-tiles.json",
                                R"({"tilecount":1,"tileproperties":{"0":{"surface":"0"}}})"),
                     "write surface tile"))
            return;

        auto rootResult = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        if (!checked(rootResult, "create fixture root"))
            return;
        auto& root = **rootResult;
        auto assets = root.assets();
        auto materials = root.content().get<MaterialDatabase>();
        if (!checked(assets, "load assets") || !checked(materials, "load materials"))
            return;
        auto dirt = (*materials)->material_id("dirt");
        if (!checked(dirt, "resolve dirt material"))
            return;

        auto distribution =
            [&](int x, int priority) -> std::expected<BiomeItemDistribution, StarException> {
            auto configured =
                BiomeItemDistribution::create(root,
                                              JsonObject{{"type", "microdungeon"},
                                                         {"microdungeons",
                                                          JsonArray{"asterboundTestMicroRetry"}},
                                                         {"priority", priority},
                                                         {"distribution",
                                                          JsonObject{{"type", "periodic"},
                                                                     {"modulus", 128}}}},
                                              42);
            if (!configured)
                return std::unexpected(std::move(configured.error()));
            return configured->to_json()
                .and_then([&](Json const& stored) { return stored.set("modulusOffset", -x); })
                .and_then([&](Json const& stored) {
                    return BiomeItemDistribution::create(**assets, stored);
                });
        };
        auto naturalFirst = distribution(40, -20);
        auto queuedFirst = distribution(48, -10);
        auto queuedRetry = distribution(56, 0);
        auto queuedAlternate = distribution(78, 0);
        auto naturalLast = distribution(61, 10);
        auto queuedReentrant = distribution(85, 5);
        if (!checked(naturalFirst, "configure first natural trial") ||
            !checked(queuedFirst, "configure first queue trial") ||
            !checked(queuedRetry, "configure failing queue trial") ||
            !checked(queuedAlternate, "configure alternate queue trial") ||
            !checked(naturalLast, "configure last natural trial") ||
            !checked(queuedReentrant, "configure reentrant queue trial"))
            return;

        auto file = File::ephemeral_file(root.random());
        if (!checked(file, "create sector storage"))
            return;
        auto worldResult = WorldServer::create(root, Vec2U{128, 128}, std::move(*file));
        if (!checked(worldResult, "create blank world"))
            return;
        auto& world = **worldResult;
        auto close = make_scope_exit([&] { checked(world.close(), "close world"); });
        auto& storage = WorldServerTestAccess::world_storage(world);
        WorldGenerator generator(world);
        auto worldTemplate = world.world_template();
        WorldRegion region;
        region.terrainSelectorIndex = 1;
        region.blockBiomeIndex = region.environmentBiomeIndex = 1;
        region.regionLiquids = {};
        auto layout = [&root, &region](Biome const& biome, bool withTerrain)
            -> std::expected<std::shared_ptr<WorldLayout>, StarException> {
            auto biomeJson = biome.to_json();
            if (!biomeJson)
                return std::unexpected(std::move(biomeJson.error()));
            JsonObject terrain{{"type", "flatSurface"},
                               {"config", JsonObject{}},
                               {"parameters", JsonObject{{"worldWidth", 128},
                                                         {"baseHeight", 48},
                                                         {"seed", 42},
                                                         {"commonality", 1}}}};
            JsonObject layer{{"yStart", 0},
                             {"boundaries", JsonArray{}},
                             {"cells", JsonArray{region.to_json()}}};
            return WorldLayout::create(root,
                                       JsonObject{{"worldSize", JsonArray{128, 128}},
                                                  {"biomes", JsonArray{std::move(*biomeJson)}},
                                                  {"terrainSelectors",
                                                   withTerrain ? JsonArray{std::move(terrain)}
                                                               : JsonArray{}},
                                                  {"layers", withTerrain
                                                                 ? JsonArray{std::move(layer)}
                                                                 : JsonArray{}},
                                                  {"regionBlending", 1},
                                                  {"playerStartSearchRegions", JsonArray{}}});
        };
        Biome biome;
        biome.mainBlock = *dirt;
        biome.materialHueShift = 37;
        biome.surfacePlaceables.itemDistributions = {std::move(*naturalFirst),
                                                     std::move(*naturalLast)};
        auto startingLayout = layout(biome, true);
        if (!checked(startingLayout, "create flat terrain"))
            return;
        worldTemplate->set_world_layout(std::move(*startingLayout));
        biome.surfacePlaceables.itemDistributions.clear();

        // Call the real generation stage directly. Storage-wide invalidation on its
        // public generation entry points intentionally rolls back and closes the DB.
        WorldStorage::Sector const original{1, 1}, other{2, 1}, empty{3, 1};
        for (auto sector : {original, other, empty}) {
            if (!checked(storage.load_sector(sector), "load base tiles") ||
                !checked(generator.generate_sector_level(storage, sector,
                                                         SectorGenerationLevel::BaseTiles),
                         "prepare base tiles"))
                return;
        }
        auto generate = [&](WorldStorage::Sector const& sector) {
            return generator.generate_sector_level(storage, sector,
                                                   SectorGenerationLevel::MicroDungeons);
        };
        auto tileAt = [&](Vec2I const& position) -> ServerTile& {
            return storage.tile_array()->modify_tile(position).value().get();
        };
        auto painted = [&](Vec2I const& position, DungeonId id) {
            auto const& tile = tileAt(position);
            return tile.foreground == *dirt && tile.background == *dirt &&
                   tile.foregroundHueShift == 37 && tile.dungeonId == id;
        };
        auto nonDungeon =
            BiomeItemDistribution::create(root,
                                          JsonObject{{"type", "treasureBox"},
                                                     {"treasureBoxSets", JsonArray{"unused"}},
                                                     {"distribution",
                                                      JsonObject{{"type", "random"},
                                                                 {"blockProbability", 1}}}},
                                          42);
        if (!checked(nonDungeon, "configure ordinary biome distribution"))
            return;
        fixture.check(!generator.enqueue_placement({}, 99), "reject an empty queue request");
        fixture.check(!generator.enqueue_placement({std::move(*nonDungeon)}, 99),
                      "reject an ordinary-only queue request");
        auto first = generator.enqueue_placement({std::move(*queuedFirst)}, 101);
        auto retry =
            generator.enqueue_placement({std::move(*queuedRetry), std::move(*queuedAlternate)},
                                        102);
        if (!checked(first, "enqueue first placement") ||
            !checked(retry, "enqueue retrying placement"))
            return;

        // Find the same progress boundary as the dungeon's modified-tile traversal:
        // one tile has been resolved, then the invalid biome index fails replacement.
        constexpr int PAINTED_Y =
            47;  // This one-row TMX anchor draws one tile below its selected position.
        Set<Vec2I> footprint;
        for (int x = 55; x <= 57; ++x)
            footprint.insert(Vec2I{x, PAINTED_Y});
        auto order = footprint.values();
        auto done = order[0], fail = order[1], remaining = order[2];
        tileAt(fail).blockBiomeIndex = 250;
        std::optional<RpcPromise<Vec2I>> appended;
        auto observer = std::make_shared<MicroDungeonFlushObserver>();
        observer->set_level(LogLevel::Debug);
        observer->onDraw = [&]() -> std::expected<void, StarException> {
            if (generate(original))
                return std::unexpected(StarException("same-sector reentry returned success"));
            auto added = generator.enqueue_placement({std::move(*queuedReentrant)}, 103);
            if (!added)
                return std::unexpected(std::move(added.error()));
            appended = std::move(*added);
            return generate(
                empty);  // Compacts the earlier fulfilled queue entry while the draw is active.
        };
        root.logger().add_sink(observer);
        auto removeObserver = make_scope_exit([&] { root.logger().remove_sink(observer); });

        auto failed = generate(original);
        if (!fixture.check(!failed && observer->draws == 3 && appended.has_value(),
                           "fail postprocessing after three native draws") ||
            !fixture.check(painted(done, 102) && tileAt(fail).foreground == BIOME_MATERIAL_ID &&
                               tileAt(remaining).foreground == BIOME_MATERIAL_ID,
                           "stop on the failing tile after completing its predecessor"))
            return;
        fixture.check(first->result().value_or(std::nullopt) == Vec2I{48, 48},
                      "finish the earlier queued draw once");
        fixture.check(retry->status() == RpcPromiseStatus::Pending,
                      "promise remains pending until all tiles resolve");
        if (!checked(generate(other), "generate a second sector while the first is suspended"))
            return;
        fixture.check(observer->draws == 4 &&
                          appended->result().value_or(std::nullopt) == Vec2I{85, 48},
                      "fulfill only the reentrant append in the other sector");
        fixture.check(retry->status() == RpcPromiseStatus::Pending &&
                          tileAt({78, PAINTED_Y}).dungeonId == NO_DUNGEON_ID,
                      "do not draw the suspended request at an alternate anchor");

        tileAt(fail).blockBiomeIndex = 1;
        tileAt(done).blockBiomeIndex =
            250;  // Reprocessing an already committed tile would now fail.
        auto noCandidates = layout(biome, false);
        if (!checked(noCandidates, "remove all eligible terrain before retry"))
            return;
        worldTemplate->set_world_layout(*noCandidates);
        if (!checked(generate(original), "resume original stage without re-sampling"))
            return;
        fixture.check(observer->draws == 5 && painted({40, PAINTED_Y}, BIOME_MICRO_DUNGEON_ID) &&
                          painted({61, PAINTED_Y}, BIOME_MICRO_DUNGEON_ID),
                      "do not redraw the earlier natural trial; draw the retained later trial");
        fixture.check(painted(fail, 102) && painted(remaining, 102) &&
                          retry->result().value_or(std::nullopt) == Vec2I{56, 48},
                      "apply the original request ID to every remaining tile before fulfilling the "
                      "original promise");
        if (!checked(generate(original), "reenter the completed stage with no candidates"))
            return;
        fixture.check(observer->draws == 5, "no painting or second fulfillment after completion");

        auto naturalRetry = distribution(106, 0);
        if (!checked(naturalRetry, "configure suspended natural trial"))
            return;
        biome.surfacePlaceables.itemDistributions.push_back(std::move(*naturalRetry));
        auto naturalLayout = layout(biome, true);
        if (!checked(naturalLayout, "restore terrain for natural trial"))
            return;
        worldTemplate->set_world_layout(std::move(*naturalLayout));
        Vec2I const naturalFailure{106, PAINTED_Y};
        tileAt(naturalFailure).blockBiomeIndex = 250;
        auto naturalFailed = generate(empty);
        if (!fixture.check(!naturalFailed && observer->draws == 6 &&
                               tileAt(naturalFailure).foreground == BIOME_MATERIAL_ID,
                           "suspend a natural draw on the real biome replacement error"))
            return;
        tileAt(naturalFailure).blockBiomeIndex = 1;
        worldTemplate->set_world_layout(std::move(*noCandidates));
        if (!checked(generate(empty), "resume suspended natural draw"))
            return;
        for (int x = 105; x <= 107; ++x)
            fixture.check(observer->draws == 6 && painted({x, PAINTED_Y}, BIOME_MICRO_DUNGEON_ID),
                          "resolve natural tiles exactly once with native dungeon IDs");

        Vec2I const protectedPosition{40, PAINTED_Y};
        // The small world's startup region can already include every sector.
        if (!checked(storage.unload_all(true),
                     "retire loaded sectors before the activation probe") ||
            !checked(storage.load_sector(original), "reload the protected tile's sector") ||
            !checked(world.set_tile_protection(77, true), "protect the probe tile"))
            return;
        tileAt(protectedPosition).dungeonId = 77;
        Vec2I const probePosition{0, 127};
        auto const probeSector = storage.tile_array()->sector_for(probePosition);
        if (!fixture.check(!storage.tile_array()->is_sector_loaded(probeSector),
                           "reserve an unloaded sector for nested activation"))
            return;
        observer->notifyDraw = observer->draws + 1;
        observer->onDraw = [&]() -> std::expected<void, StarException> {
            if (world.place_dungeon("asterboundAbsentDungeon", {110, 48}) ||
                world.is_tile_protected(protectedPosition))
                return std::unexpected(
                    StarException("Nested placement did not preserve the outer generation scope"));
            auto signalled = world.signal_region(RectI::with_size(probePosition, {1, 1}));
            if (!signalled)
                return std::unexpected(std::move(signalled.error()));
            return {};
        };
        for (bool protectionEnabled : {false, true}) {
            world.set_tile_protection_enabled(protectionEnabled);
            if (!fixture.check(world.is_tile_protected(protectedPosition) == protectionEnabled,
                               "establish incoming tile protection"))
                return;
            auto missing = world.place_dungeon("asterboundAbsentDungeon", {110, 48});
            if (!fixture.check(!missing &&
                                   world.is_tile_protected(protectedPosition) == protectionEnabled,
                               "a failed definition lookup must restore the caller's protection "
                               "setting"))
                return;
            auto placed = world.place_dungeon("asterboundTestMicroRetry", {110, 48}, 103);
            if (!checked(placed, "place a real dungeon through the server"))
                return;
            fixture.check(*placed &&
                              world.is_tile_protected(protectedPosition) == protectionEnabled,
                          "successful placement must restore the caller's protection setting");
        }
        fixture.check(storage.tile_array()->is_sector_loaded(probeSector),
                      "after a nested failure the outer placement should still load signalled "
                      "sectors synchronously");
    });

}  // namespace
