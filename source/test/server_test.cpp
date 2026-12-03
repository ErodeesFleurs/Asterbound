import star.json;
import star.xx_hash;
import star.id_map;
import star.string;
import star.thread;
import star.game_types;
import star.data_stream;
import star.rpc_promise;
import star.io_device;
import star.byte_array;
import star.data_stream_devices;
import star.data_stream_extra;

import std;
// NOLINTNEXTLINE(readability-identifier-naming): zstd C API.
typedef struct ZSTD_CCtx_s ZSTD_CCtx;
// NOLINTNEXTLINE(readability-identifier-naming): zstd C API.
typedef struct ZSTD_DCtx_s ZSTD_DCtx;
// NOLINTNEXTLINE(readability-identifier-naming): zstd C API.
typedef ZSTD_DCtx ZSTD_DStream;
// NOLINTNEXTLINE(readability-identifier-naming): zstd C API.
typedef ZSTD_CCtx ZSTD_CStream;
import star.zstd_compression;
import star.net_compatibility;
import star.set;
import star.btree;
import star.ordered_map;
import star.lru_cache;
import star.btree_database;
import star.casting;
import star.ordered_set;
import star.list;
import star.bi_map;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.worker_pool;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.image;
import star.buffer;
import star.map;
import star.ref_ptr;
import star.logging;
import star.listener;

import star.lua_root;
import star.universe;
import star.celestial_coordinate;
import star.host_address;
import star.uuid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.entity_map;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_drop;
import star.plant_database;
import star.biome;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.tile_modification;
import star.world;
import star.celestial_types;
import star.chat_types;
import star.warping;
import star.wiring;
import star.player_types;
import star.player;
import star.player_factory;
import star.entity_factory;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.cellular_light_array;
import star.cellular_lighting;
import star.cellular_liquid;
import star.world_structure;
import star.lua_components;
import star.drawable;
import star.entity_rendering;
import star.entity_rendering_types;
import star.mixer;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_client_state;
import star.interpolation_tracker;
import star.spawn_type_database;
import star.spawner;
import star.world_server;
import star.world_server_thread;
import star.world_template;
import star.system_world_server;
import star.system_world_server_thread;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.net_packet_socket;
import star.universe_connection;
import star.universe_settings;
import star.universe_server;
import star.command_processor;
import star.message_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.game_test;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.falling_blocks_agent;
import star.material_types;
import star.material_database;
import star.world_generation;
import star.item;
import star.item_drop;
import star.rect;
import star.object;
import star.object_database;
import star.format;
import star.game_timers;

#include "gtest/gtest.h"

using namespace Star;

namespace Star {

struct WorldServerTestAccess {
    using Timing = WorldServer::UpdateTiming;
    using Limit = WorldServer::ProcessingLimit;

    static std::expected<void, StarException>
    snapshot_region(WorldServer& world, ConnectionId observer, Vec2F position) {
        WorldServer::SectorSnapshotCache sectors;
        std::shared_ptr<EntityFactory const> factory;
        return world.queue_update_packets_(observer, true,
                                           {RectI::with_center(Vec2I::floor(position), {16, 16})},
                                           sectors, factory);
    }

    static auto limit_entity_ids(WorldServer& world, EntityId first, EntityId last) {
        auto original =
            std::exchange(world.entityMap_,
                          std::make_shared<EntityMap>(world.geometry().size(), first, last));
        return make_scope_exit([&world, original = std::move(original)]() mutable {
            world.entityMap_ = std::move(original);
        });
    }

    static void start_break_clock(WorldServer& world) {
        world.currentTime_ = 120;
        world.tileEntityBreakCheckTimer_ = GameTimer(0.125f);
    }

    static void set_configuration(WorldServer& world, Json settings) {
        auto updated = world.serverConfig_.set("fidelitySettings", std::move(settings));
        ASSERT_TRUE(updated) << updated.error().what();
        world.serverConfig_ = std::move(*updated);
    }

    static std::expected<std::optional<unsigned>, StarException>
    schedule(WorldServer& world, Timing timing, std::uint64_t step) {
        world.currentStep_ = step;
        return world.should_run_this_step_(timing);
    }

    static std::expected<std::optional<std::uint64_t>, StarException> limit(WorldServer& world,
                                                                            Limit limit) {
        return world.processing_limit_(limit);
    }

    static WorldStorage& world_storage(WorldServer& world) {
        return *world.worldStorage_;
    }

    static std::expected<void, StarException> generate_queued_sectors(WorldServer& world) {
        return world.worldStorage_->generate_queue({});
    }

    static std::expected<void, StarException> unload_sectors(WorldServer& world) {
        return world.worldStorage_->unload_all(true);
    }
};

}  // namespace Star

namespace {
std::expected<std::shared_ptr<WorldServer>, StarException> create_scheduling_world(Root& root) {
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return WorldServer::create(root, Vec2U(2048, 2048), *storage);
}

// Exercise Player's actual net_store failure (no identity) on the same live
// instance. There is intentionally no public API to clear a player's UUID.
struct EntityIdentityFixture : Entity {
    static void assign(Entity& entity, std::optional<String> id) {
        std::invoke(&EntityIdentityFixture::set_unique_id, entity, std::move(id));
    }
};

class BreakCountingChair : public Object {
public:
    explicit BreakCountingChair(Root& root) : Entity(root), Object(root) {}
    using Object::initialize;

    std::expected<bool, StarException> check_broken() override {
        ++checks;
        return Object::check_broken();
    }

    unsigned checks = 0;
};

std::expected<std::unique_ptr<Root>, StarException>
plant_test_root(GameTest& fixture, String const& directory, String const& overlay = {});

std::expected<std::unique_ptr<Root>, StarException>
plant_felling_test_root(GameTest& fixture, String const& directory) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto result = File::create_directories(overlay); !result)
        return std::unexpected(std::move(result.error()));
    Buffer image;
    if (auto result = Image::filled({TILE_PIXELS, TILE_PIXELS}, {255, 255, 255, 255})
                          .write_png(fixture.root().logger(), image);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = File::write_file(image.take_data(),
                                       File::relative_to(overlay, "plant-felling-tile.png"));
        !result)
        return std::unexpected(std::move(result.error()));
    return plant_test_root(fixture, directory, overlay);
}

Json plant_felling_piece(Vec2F const& offset, int segment, bool structural) {
    return JsonObject{{"image", "/plant-felling-tile.png"},
                      {"offset", json_from_vec2f(offset)},
                      {"rotationType", "dontRotate"},
                      {"rotationOffset", 0},
                      {"structuralSegment", structural},
                      {"segmentIdx", segment},
                      {"kind", structural ? Plant::Stem : Plant::Foliage},
                      {"flip", false}};
}

std::expected<std::shared_ptr<Plant>, StarException>
create_felling_plant(Root& root, Vec2I const& origin, bool ceiling, JsonArray pieces) {
    return Plant::create(root, JsonObject{{"tilePosition", json_from_vec2i(origin)},
                                          {"ceiling", ceiling},
                                          {"descriptions",
                                           JsonObject{{"description", "Felling probe"}}},
                                          {"ephemeral", false},
                                          {"stemDropConfig", JsonObject{}},
                                          {"foliageDropConfig", JsonObject{}},
                                          {"saplingDropConfig", Json()},
                                          {"tileDamageParameters",
                                           JsonObject{{"damageFactors",
                                                       JsonObject{{"plantish", 1}}},
                                                      {"damageRecovery", 0}}},
                                          {"fallsWhenDead", true},
                                          {"pieces", std::move(pieces)}});
}

TileDamage blockish_hit(TileDamageParameters const& parameters, float fraction) {
    return {TileDamageType::Blockish,
            fraction / parameters.damage_fraction({TileDamageType::Blockish, 1.0f}),
            parameters.required_harvest_level()};
}
}  // namespace

const GameTestRegistration FIRST_REPLICA_RETRY(
    "WorldSnapshot", "FirstVisibilityRetriesUnpublishedPlayer", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto world = create_scheduling_world(root);
        if (!fixture.check(world.has_value(), "open the server world"))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check((*world)->close().has_value(), "close the server world"); });
        constexpr ConnectionId OWNER = MIN_CLIENT_CONNECTION_ID, OBSERVER = OWNER + 1;
        for (auto connection : {OWNER, OBSERVER}) {
            auto joined =
                (*world)->add_client(connection, SpawnTargetPosition(Vec2F(1024, 1024)), true);
            if (!fixture.check(joined && *joined, "join the local world") ||
                !fixture.check((*world)
                                   ->handle_incoming_packets(connection,
                                                             {std::make_shared<
                                                                 WorldStartAcknowledgePacket>()})
                                   .has_value(),
                               "acknowledge world start"))
                return;
        }
        auto players = root.player_factory();
        if (!fixture.check(players.has_value(), "acquire the player factory"))
            return;
        auto donor = (*players)->create();
        if (!fixture.check(donor && (*donor)->finalize_creation(),
                           "create a player with a real identity"))
            return;
        auto idRange = connection_entity_space(OWNER);
        auto store = (*donor)->net_store({});
        auto initial = (*donor)->write_net_state(0, {});
        if (!fixture.check(idRange && store && initial, "encode the player's creation data"))
            return;
        auto id = idRange->first;
        if (!fixture.check((*world)
                               ->handle_incoming_packets(OWNER,
                                                         {std::make_shared<
                                                             EntityCreatePacket>(EntityType::Player,
                                                                                 *store,
                                                                                 initial->first,
                                                                                 id)})
                               .has_value(),
                           "accept the owner's player"))
            return;
        auto replica = as<Player>((*world)->entity(id));
        if (!fixture.check(replica && replica->unique_id(), "publish the server-side player"))
            return;
        auto identity = replica->unique_id();
        auto send = [&] {
            return WorldServerTestAccess::snapshot_region(**world, OBSERVER, replica->position());
        };
        unsigned creates = 0;
        auto collect = [&] {
            auto packets = (*world)->get_outgoing_packets(OBSERVER);
            if (!fixture.check(packets.has_value(), "collect visibility packets"))
                return;
            for (auto const& packet : *packets) {
                if (auto create = as<EntityCreatePacket>(packet);
                    create && create->entityId == id) {
                    ++creates;
                    fixture.check(create->storeData == *store && !create->firstNetState.empty(),
                                  "retry publishes the original player identity and a full initial "
                                  "state");
                } else if (auto update = as<EntityUpdateSetPacket>(packet);
                           update && update->deltas.contains(id)) {
                    fixture.check(creates == 1, "no delta precedes the player's creation");
                }
            }
        };
        EntityIdentityFixture::assign(*replica, std::nullopt);
        auto failed = send();
        EntityIdentityFixture::assign(*replica, std::move(identity));
        if (!fixture.check(!failed && failed.error().is<PlayerException>(),
                           "player store rejects the missing identity"))
            return;
        collect();
        fixture.check(creates == 0, "a failed store publishes no player");
        if (!fixture.check(send().has_value(),
                           "retry the repaired player without resetting visibility"))
            return;
        collect();
        if (!fixture.check(send().has_value(), "send the stable snapshot"))
            return;
        collect();
        fixture.check(creates == 1, "observer receives exactly one creation after repair");
    });

const GameTestRegistration SERVER_BREAK_CLOCK(
    "GameTimers", "GlobalBreakRequestsFollowElapsedSteps", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto world = create_scheduling_world(root).value();
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        Vec2I const pos(1024, 1024);
        world->generate_region(RectI::with_size(pos - Vec2I(40, 40), {80, 80})).value();
        for (int x = -3; x <= 3; ++x) {
            auto& floor = world->modify_server_tile(pos + Vec2I(x, -1)).value().value().get();
            floor.foreground = STRUCTURE_MATERIAL_ID;
            floor.update_collision(CollisionKind::Block);
        }
        auto chair = std::make_shared<BreakCountingChair>(root);
        chair
            ->initialize(root.object_database().value()->get_config("woodenchair").value(),
                         JsonObject())
            .value();
        chair->set_tile_position(pos).value();
        world->add_entity(chair).value();
        WorldServerTestAccess::start_break_clock(*world);
        auto const before = chair->checks;
        for (unsigned step = 1; step <= 12; ++step) {
            // Idle for two steps: the periodic clock must still advance.
            if (step > 2)
                world->request_global_break_check();
            world->update(0.03125f).value();
            EXPECT_EQ(chair->checks - before, step / 4) << step;
        }
    });

const GameTestRegistration FOREGROUND_TILE_DAMAGE_BATCH(
    "WorldServerTileDamage", "ForegroundBatchDeduplicatesWrappedBlocksAndReportsProtection",
    [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({-3, 1023}, {6, 4})));
        ASSERT_TRUE(world.entity_ids().empty());

        auto materials = fixture.root().material_database();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        auto parameters = (*materials)->material_damage_parameters(*dirt);
        ASSERT_TRUE(parameters) << parameters.error().what();
        ASSERT_GT(parameters->get().damage_fraction({TileDamageType::Blockish, 1.0f}), 0.0f);
        auto const hit = blockish_hit(parameters->get(), 0.25f);

        Vec2I const east{0, 1024}, west{2046, 1024}, protectedPos{2047, 1024};
        constexpr DungeonId PROTECTED_ID = 77;
        world.set_tile_protection_enabled(true);
        ASSERT_TRUE(world.set_tile_protection(PROTECTED_ID, true));
        for (auto const& pos : {east, west, protectedPos}) {
            auto tile = world.modify_server_tile(pos);
            ASSERT_TRUE(tile && *tile);
            (*tile)->get().foreground = (*tile)->get().background = *dirt;
            (*tile)->get().update_collision(CollisionKind::Block);
        }
        world.modify_server_tile(protectedPos).value().value().get().dungeonId = PROTECTED_ID;

        Vec2F const source{1.5f, 1024.5f};
        EXPECT_EQ(world.damage_tiles({{1, 1024}, {2047, -1}}, TileLayer::Foreground, source, hit),
                  TileDamageResult::None);
        EXPECT_EQ(world.damage_tiles({{-1, 1024}}, TileLayer::Foreground, source, hit),
                  TileDamageResult::Protected);
        // The protected tile sorts after the normal ones, but must not mask a normal hit.
        auto result =
            world.damage_tiles({{2048, 1024}, {-2, 1024}, east, protectedPos, west, east},
                               TileLayer::Foreground, source, hit);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(*result, TileDamageResult::Normal);
        for (auto const& pos : {east, west}) {
            auto const& tile = world.get_server_tile(pos).value().get();
            EXPECT_FLOAT_EQ(tile.foregroundDamage.damage_percentage(), 0.25f);
            EXPECT_EQ(tile.foregroundDamage.source_position(), source);
            EXPECT_TRUE(tile.backgroundDamage.healthy());
        }
        auto const& protectedTile = world.get_server_tile(protectedPos).value().get();
        EXPECT_TRUE(protectedTile.foregroundDamage.damage_protected());
        EXPECT_FALSE(protectedTile.foregroundDamage.dead());
        EXPECT_TRUE(protectedTile.backgroundDamage.healthy());
    });

const GameTestRegistration ROOTED_TILE_DAMAGE_BATCH(
    "WorldServerTileDamage", "RootHitReachesUnlistedOriginAcrossWrappedDuplicates",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = plant_felling_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({-2, 1020}, {6, 8})));

        Vec2I const origin{0, 1024}, support{0, 1023};
        auto dirt = (*root)->material_database().value()->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        auto supportTile = world.modify_server_tile(support);
        ASSERT_TRUE(supportTile && *supportTile);
        (*supportTile)->get().foreground = *dirt;
        (*supportTile)->get().update_collision(CollisionKind::Block);

        auto plant = create_felling_plant(
            **root, origin, false,
            {plant_felling_piece({0, 0}, 0, true), plant_felling_piece({-1, 2}, 1, true)});
        ASSERT_TRUE(plant) << plant.error().what();
        ASSERT_TRUE(world.add_entity(*plant));
        ASSERT_EQ((*supportTile)->get().rootSource, origin);
        ASSERT_TRUE((*plant)->spaces().contains({-1, 2}));

        Vec2F const source{2, 1024};
        // Hitting only the support would send an empty hit list to Plant if its
        // origin were not added by the server.
        ASSERT_EQ(world.damage_tiles({{2048, 1023}, support}, TileLayer::Foreground, source,
                                     {TileDamageType::Plantish, 0.25f}),
                  TileDamageResult::Normal);
        List<Vec2I> const hits{{-1, 1026}, {2047, 1026}, {-2048, 1023}, support};
        // Both the support and the directly hit stem reach the same entity.
        // Applying 0.5 twice would fell it before the final hit.
        ASSERT_EQ(world.damage_tiles(hits, TileLayer::Foreground, source,
                                     {TileDamageType::Plantish, 0.5f}),
                  TileDamageResult::Normal);
        EXPECT_EQ((*plant)->pieces().size(), 2u);
        EXPECT_EQ((*plant)->should_destroy(), false);

        ASSERT_EQ(world.damage_tiles(hits, TileLayer::Foreground, source,
                                     {TileDamageType::Plantish, 0.25f}),
                  TileDamageResult::Normal);
        // An upper-only hit would leave the base intact. Routing via the support
        // makes the origin the lowest hit, so both segments are felled.
        EXPECT_TRUE((*plant)->pieces().empty());
        EXPECT_EQ((*plant)->should_destroy(), true);
        EXPECT_EQ((*supportTile)->get().foreground, *dirt);
        EXPECT_TRUE((*supportTile)->get().foregroundDamage.healthy());
        EXPECT_EQ(world.entity_ids().size(), 3u); // Plant and two native PlantDrops.
    });

const GameTestRegistration LAYERED_TILE_DAMAGE_RECOVERY(
    "WorldServerTileDamage", "RecoversBothLayersAndDestroysForegroundBeforeBackground",
    [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        world.set_spawning_enabled(false);
        JsonObject timing{{"blockDamageUpdate", JsonArray{1, 0}}};
        for (std::string_view name : {"wiringUpdate", "liquidUpdate", "fallingBlocksUpdate",
                                      "worldStorageTick", "worldStorageGenerate", "environmentUpdate"})
            timing[name] = JsonArray{64, 0};
        WorldServerTestAccess::set_configuration(world, JsonObject{{"high", std::move(timing)}});
        ASSERT_TRUE(world.set_fidelity(WorldServerFidelity::High));
        ASSERT_TRUE(world.generate_region(RectI::with_size({1022, 1022}, {6, 6})));
        ASSERT_TRUE(world.entity_ids().empty());

        auto materials = fixture.root().material_database();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        ASSERT_TRUE(dirt) << dirt.error().what();
        ASSERT_TRUE(stone) << stone.error().what();
        auto front = (*materials)->material_damage_parameters(*dirt);
        auto back = (*materials)->material_damage_parameters(*stone);
        ASSERT_TRUE(front) << front.error().what();
        ASSERT_TRUE(back) << back.error().what();
        for (auto const& parameters : {*front, *back}) {
            ASSERT_GT(parameters.get().damage_fraction({TileDamageType::Blockish, 1.0f}), 0.0f);
            ASSERT_GT(parameters.get().recovery_fraction(1.0f), 0.0f);
        }

        Vec2I const recovering{1024, 1024}, destroyed{1025, 1024};
        for (auto const& pos : {recovering, destroyed}) {
            auto tile = world.modify_server_tile(pos);
            ASSERT_TRUE(tile && *tile);
            (*tile)->get().foreground = *dirt;
            (*tile)->get().background = *stone;
            (*tile)->get().update_collision(CollisionKind::Block);
        }
        Vec2F const source{1023.5f, 1024.5f};
        ASSERT_EQ(world.damage_tiles({recovering}, TileLayer::Foreground, source,
                                     blockish_hit(front->get(), 0.25f)),
                  TileDamageResult::Normal);
        ASSERT_EQ(world.damage_tiles({recovering}, TileLayer::Background, source,
                                     blockish_hit(back->get(), 0.375f)),
                  TileDamageResult::Normal);
        // Submit background first; the recovery tick must still destroy foreground first.
        ASSERT_EQ(world.damage_tiles({destroyed}, TileLayer::Background, source,
                                     blockish_hit(back->get(), 2.0f)),
                  TileDamageResult::Normal);
        ASSERT_EQ(world.damage_tiles({destroyed}, TileLayer::Foreground, source,
                                     blockish_hit(front->get(), 2.0f)),
                  TileDamageResult::Normal);
        auto const& before = world.get_server_tile(destroyed).value().get();
        EXPECT_TRUE(before.foregroundDamage.dead());
        EXPECT_TRUE(before.backgroundDamage.dead());
        EXPECT_EQ(before.foreground, *dirt);
        EXPECT_EQ(before.background, *stone);

        float const dt = std::min(1.0f / 60.0f,
                                  0.125f / std::max(front->get().recovery_fraction(1.0f),
                                                    back->get().recovery_fraction(1.0f)));
        auto updated = world.update(dt);
        ASSERT_TRUE(updated) << updated.error().what();
        auto const& repaired = world.get_server_tile(recovering).value().get();
        EXPECT_EQ(repaired.foreground, *dirt);
        EXPECT_EQ(repaired.background, *stone);
        EXPECT_FLOAT_EQ(repaired.foregroundDamage.damage_percentage(),
                        0.25f - front->get().recovery_fraction(dt));
        EXPECT_FLOAT_EQ(repaired.backgroundDamage.damage_percentage(),
                        0.375f - back->get().recovery_fraction(dt));

        auto const& after = world.get_server_tile(destroyed).value().get();
        EXPECT_EQ(after.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(after.background, EMPTY_MATERIAL_ID);
        EXPECT_TRUE(after.foregroundDamage.healthy());
        EXPECT_TRUE(after.backgroundDamage.healthy());
        EXPECT_EQ(after.dungeonId, DESTROYED_BLOCK_DUNGEON_ID);
        auto ids = world.entity_ids();
        ASSERT_EQ(ids.size(), 2u);
        std::sort(ids.begin(), ids.end()); // Drop IDs are assigned in publication order.
        auto frontDrop = as<ItemDrop>(world.entity(ids[0]));
        auto backDrop = as<ItemDrop>(world.entity(ids[1]));
        ASSERT_TRUE(frontDrop && frontDrop->item() && backDrop && backDrop->item());
        EXPECT_EQ(frontDrop->item()->name(), String("dirtmaterial"));
        EXPECT_EQ(backDrop->item()->name(), String("cobblestonematerial"));
    });

const GameTestRegistration PLANT_FELLING(
    "PlantFelling", "WrappedTiesAndRetryAfterSecondPublicationFails", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = plant_felling_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({-4, 1018}, {16, 28})));

        // Use native ID exhaustion, not a stubbed addEntity: the standing tree and
        // two blockers occupy three of four slots, so the second drop is rejected.
        auto capacity = WorldServerTestAccess::limit_entity_ids(world, 500, 503);
        auto removeProbes = make_scope_exit([&] {
            for (auto id : world.entity_ids())
                EXPECT_TRUE(world.remove_entity(id, false));
        });
        auto const piece = plant_felling_piece;
        auto makePlant = [&](Vec2I const& origin, bool ceiling, JsonArray pieces) {
            return create_felling_plant(**root, origin, ceiling, std::move(pieces));
        };
        auto standingOffsets = [](Plant const& plant) {
            List<Vec2F> offsets;
            for (auto const& piece : plant.pieces())
                offsets.push_back(piece.offset);
            return offsets;
        };
        auto expectDrop = [&](std::shared_ptr<PlantDrop> const& drop, Vec2F const& origin,
                              bool first, List<Vec2F> const& offsets, RectF const& bounds,
                              RectF const& stemBounds) {
            ASSERT_TRUE(drop);
            EXPECT_EQ(world.geometry().diff(drop->position(), origin), Vec2F());
            auto wire = drop->net_store();
            ASSERT_TRUE(wire) << wire.error().what();
            DataStreamReader stream(wire->span());
            ASSERT_TRUE(stream.read<float>());  // Timeout.
            EXPECT_EQ(stream.read<bool>(), first);
            ASSERT_TRUE(stream.read<String>());  // Description.
            EXPECT_EQ(stream.read<RectF>(), bounds);
            EXPECT_EQ(stream.read<RectF>(), stemBounds);
            ASSERT_TRUE(stream.read<float>());  // Rotation rate.
            List<Vec2F> actual;
            auto readOffsets =
                stream.read_container(actual,
                                      [](DataStream& stream,
                                         Vec2F& offset) -> std::expected<void, StarException> {
                                          if (auto image = stream.read<AssetPath>(); !image)
                                              return std::unexpected(std::move(image.error()));
                                          if (auto x = stream.read(offset[0]); !x)
                                              return x;
                                          if (auto y = stream.read(offset[1]); !y)
                                              return y;
                                          if (auto flip = stream.read<bool>(); !flip)
                                              return std::unexpected(std::move(flip.error()));
                                          if (auto kind = stream.read<Plant::PlantPieceKind>();
                                              !kind)
                                              return std::unexpected(std::move(kind.error()));
                                          return {};
                                      });
            ASSERT_TRUE(readOffsets) << readOffsets.error().what();
            EXPECT_EQ(actual, offsets);
        };

        auto floor =
            makePlant({0, 1024}, false,
                      {piece({0, 0}, 0, true), piece({0, 2}, 8, true), piece({2, 3}, 6, true),
                       piece({-1, 2}, 3, true), piece({1, 3}, 8, false), piece({1, 1}, 0, false),
                       piece({-2, 3}, 3, false), piece({3, 4}, 6, false)});
        auto blocker = makePlant({8, 1024}, false, {piece({0, 0}, 0, true)});
        auto secondBlocker = makePlant({9, 1024}, false, {piece({0, 0}, 0, true)});
        ASSERT_TRUE(floor) << floor.error().what();
        ASSERT_TRUE(blocker) << blocker.error().what();
        ASSERT_TRUE(secondBlocker) << secondBlocker.error().what();
        for (auto const& position :
             {Vec2I(0, 1023), Vec2I(8, 1023), Vec2I(9, 1023), Vec2I(0, 1041)}) {
            auto support = world.modify_server_tile(position);
            ASSERT_TRUE(support && *support);
            (*support)->get().foreground = STRUCTURE_MATERIAL_ID;
        }
        ASSERT_TRUE(world.add_entity(*floor, 500));
        ASSERT_TRUE(world.add_entity(*blocker, 502));
        ASSERT_TRUE(world.add_entity(*secondBlocker, 503));

        constexpr std::uint64_t SEED = 271828;
        (*root)->random().seed(SEED);
        RandomService oracle(SEED);
        ASSERT_TRUE(oracle.uniform_float(-0.3f, 0.3f));
        TileDamage const lethal(TileDamageType::Plantish, 2.0f);
        // Different canonical X positions at the same height, with the seam target
        // appearing before the other hit. Floor chooses the last piece-space match.
        auto failed = (*floor)->damage_tiles({{17, 1029}, {2047, 1026}, {0, 1026}, {-1, 1026}},
                                             {2.0f, 1026.0f}, lethal);
        ASSERT_FALSE(failed);
        EXPECT_NE(std::string_view(failed.error().what()).find("No more entity id space"),
                  std::string_view::npos);
        auto first = as<PlantDrop>(world.entity(501));
        expectDrop(first, {-0.5f, 1026.0f}, true, {{-0.5f, 0}, {-1.5f, 1}}, RectF({-1, 0}, {1, 2}),
                   RectF({0, 0}, {1, 1}));
        EXPECT_EQ(standingOffsets(**floor),
                  (List<Vec2F>{{0, 0}, {0, 2}, {2, 3}, {1, 3}, {1, 1}, {3, 4}}));
        EXPECT_EQ((*floor)->spaces().contains({-1, 2}), false);
        EXPECT_EQ((*floor)->spaces().contains({0, 2}), true);
        EXPECT_EQ((*floor)->should_destroy(), false);
        EXPECT_FALSE((*floor)->check_broken());  // Still out of IDs; the same cut is pending.
        EXPECT_EQ(world.entity(501), first);

        ASSERT_TRUE(world.remove_entity(502, false));
        ASSERT_TRUE(world.remove_entity(503, false));
        ASSERT_TRUE((*floor)->update(0.0f, 1));  // No new hit or break request.
        EXPECT_EQ(world.entity(501), first);
        expectDrop(as<PlantDrop>(world.entity(502)), {-0.5f, 1026.0f}, false,
                   {{2.5f, 1}, {3.5f, 2}}, RectF({3, 1}, {5, 3}), RectF({3, 1}, {4, 2}));
        // The last group is constructed only after retry, using remapped indices.
        expectDrop(as<PlantDrop>(world.entity(503)), {-0.5f, 1026.0f}, false,
                   {{0.5f, 0}, {1.5f, 1}}, RectF({1, 0}, {3, 2}), RectF({1, 0}, {2, 1}));
        EXPECT_EQ(standingOffsets(**floor), (List<Vec2F>{{0, 0}, {1, 1}}));
        EXPECT_EQ((*floor)->roots(), (List<Vec2I>{{0, -1}}));
        EXPECT_EQ((*floor)->check_broken(), false);
        EXPECT_EQ((*root)->random().next_u64(), oracle.next_u64());

        // Root loss falls from the bottom of the remaining ground piece.
        ASSERT_TRUE(world.remove_entity(501, false));
        auto removedSupport = world.modify_server_tile({0, 1023});
        ASSERT_TRUE(removedSupport && *removedSupport);
        (*removedSupport)->get().foreground = EMPTY_MATERIAL_ID;
        EXPECT_EQ((*floor)->check_broken(), false);
        EXPECT_EQ((*floor)->should_destroy(), true);
        expectDrop(as<PlantDrop>(world.entity(501)), {0.5f, 1024.0f}, true, {{-0.5f, 0}, {0.5f, 1}},
                   RectF({-1, 0}, {1, 2}), RectF({-1, 0}, {0, 1}));
        ASSERT_TRUE(world.remove_entity(500, false));
        ASSERT_TRUE(world.remove_entity(501, false));
        ASSERT_TRUE(world.remove_entity(502, false));
        ASSERT_TRUE(world.remove_entity(503, false));

        auto ceiling = makePlant({0, 1040}, true,
                                 {piece({0, 0}, 0, true), piece({0, -2}, 8, true),
                                  piece({-1, -2}, 3, true), piece({1, -3}, 8, false)});
        ASSERT_TRUE(ceiling) << ceiling.error().what();
        ASSERT_TRUE(world.add_entity(*ceiling, 500));
        // The ceiling keeps the first piece-space at equal Y and breaks at its top;
        // the other equally-high structural group remains standing.
        EXPECT_EQ((*ceiling)->damage_tiles({{17, 1034}, {2047, 1038}, {0, 1038}}, {2.0f, 1038.0f},
                                           lethal),
                  true);
        List<std::shared_ptr<PlantDrop>> ceilingDrops;
        for (auto id : world.entity_ids()) {
            if (auto drop = as<PlantDrop>(world.entity(id)))
                ceilingDrops.push_back(std::move(drop));
        }
        ASSERT_EQ(ceilingDrops.size(), 1u);
        expectDrop(ceilingDrops.front(), {0.5f, 1039.0f}, true, {{-0.5f, -1}, {0.5f, -2}},
                   RectF({-1, -2}, {1, 0}), RectF({-1, -1}, {0, 0}));
        EXPECT_EQ(standingOffsets(**ceiling), (List<Vec2F>{{0, 0}, {-1, -2}}));
        EXPECT_EQ((*ceiling)->roots(), (List<Vec2I>{{0, 1}}));
    });

namespace {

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

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto rootResult = Root::create(std::move(settings));
        if (!checked(rootResult, "create fixture root"))
            return;
        auto& root = **rootResult;
        auto assets = root.assets();
        auto materials = root.material_database();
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
        auto worldResult = WorldServer::create(root, Vec2U{128, 128}, *file);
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

const GameTestRegistration FALLING_BLOCK_WORLD_EDGES(
    "FallingBlocksWorld", "UnloadedSectorEdgesAndWrappedMoves", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto facade = FallingBlocksWorld::create(world);
        ASSERT_TRUE(facade) << facade.error().what();
        auto& blocks = **facade;
        Vec2I sourcePos(0, 1024), targetPos(-1, 1023);
        auto cell = [](Vec2I const& pos) { return RectI::with_size(pos, {1, 1}); };
        // The player's initial generation radius can include this seam. Start
        // with an empty activation queue and explicitly unload the startup sectors.
        ASSERT_TRUE(WorldServerTestAccess::generate_queued_sectors(world));
        ASSERT_TRUE(WorldServerTestAccess::unload_sectors(world));
        // No synchronous generation: the unloaded source is stationary, yet both
        // it and the distinct sector below it must become active on queue drain.
        ASSERT_EQ(world.region_active(cell(sourcePos)), false);
        ASSERT_EQ(world.region_active(cell({0, 1023})), false);
        ASSERT_EQ(blocks.source_behavior(sourcePos), FallingBehavior::Stationary);
        ASSERT_TRUE(WorldServerTestAccess::generate_queued_sectors(world));
        EXPECT_EQ(world.region_active(cell(sourcePos)), true);
        EXPECT_EQ(world.region_active(cell({0, 1023})), true);

        ASSERT_TRUE(world.generate_region(cell(targetPos)));
        auto sourceTile = world.modify_server_tile(sourcePos);
        auto targetTile = world.modify_server_tile({2047, 1023});
        ASSERT_TRUE(sourceTile && *sourceTile && targetTile && *targetTile);
        auto& source = (*sourceTile)->get();
        auto& target = (*targetTile)->get();
        auto materials = fixture.root().material_database();
        ASSERT_TRUE(materials);
        auto sand = (*materials)->material_id("sand");
        ASSERT_TRUE(sand);
        source.foreground = *sand;
        source.foregroundHueShift = 29;
        source.foregroundColorVariant = 3;
        source.update_collision(CollisionKind::Block);
        target.foreground = EMPTY_MATERIAL_ID;
        target.update_collision(CollisionKind::None);
        source.rootSource = sourcePos;
        EXPECT_EQ(blocks.source_behavior(sourcePos), FallingBehavior::Stationary);
        source.rootSource.reset();
        EXPECT_EQ(blocks.source_behavior(sourcePos), FallingBehavior::Cascading);
        target.rootSource = sourcePos;
        EXPECT_EQ(blocks.target_open(targetPos), false);
        target.rootSource.reset();
        EXPECT_EQ(blocks.target_open(targetPos), true);
        EXPECT_EQ(blocks.target_open({std::numeric_limits<int>::max(), 1023}), true);
        EXPECT_EQ(blocks.target_open({0, std::numeric_limits<int>::max()}), false);

        // An unavailable endpoint must not change the other end. A failed
        // collision lookup must not install the source material or its appearance.
        auto unavailable = blocks.move_block(sourcePos, {0, -1});
        ASSERT_TRUE(unavailable);
        EXPECT_EQ(*unavailable, BlockMoveResult::Unchanged);
        EXPECT_EQ(source.foreground, *sand);
        MaterialId missing = 0;
        while (missing < FIRST_META_MATERIAL_ID && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_LT(missing, FIRST_META_MATERIAL_ID);
        source.foreground = missing;
        target.foregroundHueShift = 18;
        target.foregroundColorVariant = 1;
        auto failed = blocks.move_block(sourcePos, targetPos);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().result, BlockMoveResult::Unchanged);
        EXPECT_EQ(source.foreground, missing);
        EXPECT_EQ(target.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(target.foregroundHueShift, 18);
        EXPECT_EQ(target.foregroundColorVariant, 1);
        EXPECT_EQ(target.get_collision(), CollisionKind::None);

        source.foreground = *sand;
        auto moved = blocks.move_block(sourcePos, targetPos);
        ASSERT_TRUE(moved) << moved.error().cause.what();
        EXPECT_EQ(*moved, BlockMoveResult::Changed);
        EXPECT_EQ(source.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(source.get_collision(), CollisionKind::None);
        EXPECT_EQ(target.foreground, *sand);
        EXPECT_EQ(target.foregroundHueShift, 29);
        EXPECT_EQ(target.foregroundColorVariant, 3);
        EXPECT_EQ(target.get_collision(), CollisionKind::Block);
        EXPECT_EQ(blocks.target_open(targetPos), false);
    });

const GameTestRegistration FALLING_BLOCK_PROTECTION(
    "FallingBlocksWorld", "ProtectedModOnlyAndMaterialDrops", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto facade = FallingBlocksWorld::create(world);
        ASSERT_TRUE(facade);
        auto& blocks = **facade;
        Vec2I sourcePos(1024, 1025), targetPos(1024, 1024);
        ASSERT_TRUE(world.generate_region(RectI::with_size(targetPos, {1, 2})));
        auto sourceTile = world.modify_server_tile(sourcePos);
        auto targetTile = world.modify_server_tile(targetPos);
        ASSERT_TRUE(sourceTile && *sourceTile && targetTile && *targetTile);
        auto& source = (*sourceTile)->get();
        auto& target = (*targetTile)->get();
        target.dungeonId = 17;
        target.foreground = EMPTY_MATERIAL_ID;
        world.set_tile_protection_enabled(true);
        ASSERT_TRUE(world.set_tile_protection(17, true));
        auto materials = fixture.root().material_database();
        ASSERT_TRUE(materials);
        auto sand = (*materials)->material_id("sand");
        auto grass = (*materials)->mod_id("grass");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(sand && grass && copper);
        auto drops = [&]() {
            std::multiset<String> names;
            for (auto id : world.entity_ids()) {
                if (auto drop = as<ItemDrop>(world.entity(id)))
                    names.insert(drop->item()->name());
            }
            return names;
        };
        auto initial = drops();
        source.foreground = *sand;
        source.update_collision(CollisionKind::Block);
        source.foregroundMod = *grass;
        auto stripped = blocks.move_block(sourcePos, targetPos);
        ASSERT_TRUE(stripped) << stripped.error().cause.what();
        EXPECT_EQ(*stripped, BlockMoveResult::Changed);
        EXPECT_EQ(source.foreground, *sand);
        EXPECT_EQ(source.foregroundMod, NO_MOD_ID);
        EXPECT_EQ(source.get_collision(), CollisionKind::Block);
        EXPECT_EQ(target.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(drops(), initial);

        // A co-breaking mod and its material emit two distinct item entities.
        source.foregroundMod = *copper;
        auto broken = blocks.move_block(sourcePos, targetPos);
        ASSERT_TRUE(broken) << broken.error().cause.what();
        EXPECT_EQ(*broken, BlockMoveResult::Changed);
        EXPECT_EQ(source.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(source.foregroundMod, NO_MOD_ID);
        EXPECT_EQ(source.get_collision(), CollisionKind::None);
        EXPECT_EQ(target.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(target.dungeonId, 17);
        initial.insert("sand");
        initial.insert("copperore");
        EXPECT_EQ(drops(), initial);
        auto again = blocks.move_block(sourcePos, targetPos);
        ASSERT_TRUE(again);
        EXPECT_EQ(*again, BlockMoveResult::Unchanged);
        EXPECT_EQ(drops(), initial);

        // A chair occupies empty foreground spaces, independently of rooted
        // material. Probe one of its actual footprint cells, not its bounding box.
        Vec2I chairPos(1032, 1024);
        ASSERT_TRUE(world.generate_region(RectI::with_size(chairPos - Vec2I(3, 1), {7, 6})));
        for (int x = -3; x <= 3; ++x) {
            auto floor = world.modify_server_tile(chairPos + Vec2I(x, -1));
            ASSERT_TRUE(floor && *floor);
            (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*floor)->get().update_collision(CollisionKind::Block);
        }
        auto objects = fixture.root().object_database();
        ASSERT_TRUE(objects);
        auto chair =
            (*objects)->create_for_placement(world, "woodenchair", chairPos, Direction::Left);
        ASSERT_TRUE(chair && *chair);
        ASSERT_TRUE(world.add_entity(*chair));
        auto spaces = (*chair)->spaces();
        ASSERT_FALSE(spaces.empty());
        auto occupiedPos = chairPos + spaces.front();
        auto occupied = world.get_server_tile(occupiedPos);
        ASSERT_TRUE(occupied);
        ASSERT_EQ(occupied->get().foreground, EMPTY_MATERIAL_ID);
        ASSERT_FALSE(occupied->get().rootSource);
        EXPECT_EQ(blocks.target_open(occupiedPos), false);
        EXPECT_EQ(blocks.source_behavior(occupiedPos), FallingBehavior::Stationary);
    });

const GameTestRegistration FALLING_BLOCK_PARTIAL_DROP(
    "FallingBlocksWorld", "RetryAfterSecondProtectedDropFails", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto items = File::relative_to(overlay, "items/generic/crafting");
        ASSERT_TRUE(File::create_directories(items));
        // Only copper fails during ItemDrop::init. The first (sand) entity has
        // already been published when the second addEntity reports the error.
        ASSERT_TRUE(
            File::
                write_file(String(
                               R"([{"op":"add","path":"/itemDrop","value":{"scripts":[false]}}])"),
                           File::relative_to(items, "copperore.item.patch")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto facade = FallingBlocksWorld::create(world);
        ASSERT_TRUE(facade);
        auto agent = FallingBlocksAgent::create(*facade, 471, 1);
        ASSERT_TRUE(agent);
        Vec2I sourcePos(1024, 1025), targetPos(1024, 1024);
        ASSERT_TRUE(world.generate_region(RectI::with_size(targetPos, {1, 2})));
        auto sourceTile = world.modify_server_tile(sourcePos);
        auto targetTile = world.modify_server_tile(targetPos);
        ASSERT_TRUE(sourceTile && *sourceTile && targetTile && *targetTile);
        auto& source = (*sourceTile)->get();
        auto& target = (*targetTile)->get();
        target.dungeonId = 17;
        target.foreground = EMPTY_MATERIAL_ID;
        world.set_tile_protection_enabled(true);
        ASSERT_TRUE(world.set_tile_protection(17, true));
        auto materials = (*root)->material_database();
        ASSERT_TRUE(materials);
        auto sand = (*materials)->material_id("sand");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(sand && copper);
        source.foreground = *sand;
        source.foregroundMod = *copper;
        source.update_collision(CollisionKind::Block);
        auto initial = world.entity_ids().size();
        (*agent)->visit_location(sourcePos);
        auto failed = (*agent)->update();
        ASSERT_FALSE(failed);
        EXPECT_EQ(source.foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(source.foregroundMod, NO_MOD_ID);
        EXPECT_EQ(target.foreground, EMPTY_MATERIAL_ID);
        ASSERT_EQ(world.entity_ids().size(), initial + 1);
        unsigned sandDrops = 0;
        for (auto id : world.entity_ids()) {
            if (auto drop = as<ItemDrop>(world.entity(id)); drop && drop->item()->name() == "sand")
                ++sandDrops;
        }
        EXPECT_EQ(sandDrops, 1u);
        ASSERT_TRUE((*agent)->update());
        ASSERT_TRUE((*agent)->update());
        EXPECT_EQ(world.entity_ids().size(), initial + 1);
    });

const GameTestRegistration SERVER_RUN("ServerTest", "Run", [](GameTest& fixture) {
    auto server =
        UniverseServer::create(fixture.root(), fixture.root().to_storage_path("universe"));
    ASSERT_TRUE(server) << server.error().what();
    auto started = (*server)->start();
    ASSERT_TRUE(started) << started.error().what();
    auto stopped = (*server)->stop();
    EXPECT_TRUE(stopped) << (stopped ? "" : stopped.error().what());
    auto joined = (*server)->join();
    ASSERT_TRUE(joined) << joined.error().what();
});

const GameTestRegistration
    COMMAND_DISPATCH("ServerTest", "CommandDispatchAndPatchedHelp", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"replace","path":"/basicCommands","value":{"z":"last","topic":"first","help":"footer"}},
    {"op":"replace","path":"/openSbCommands","value":{"topic":"second","mod":"patched command"}},
    {"op":"replace","path":"/adminCommands","value":{"secret":"admin topic"}},
    {"op":"replace","path":"/basicHelpText","value":"Basic: <commands>"},
    {"op":"replace","path":"/openSbHelpText","value":"Mod: <commands>"},
    {"op":"remove","path":"/openSbDebugCommands"}
  ])"),
                                     File::relative_to(overlay, "help.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"replace","path":"/commandProcessorScripts","value":["/command_probe.lua"]}
  ])"),
                                     File::relative_to(overlay, "universe_server.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(
    function command(name, id, args)
      return name .. ":" .. table.concat(args, "|")
    end
  )"),
                                     File::relative_to(overlay, "command_probe.lua")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto config = (*root)->configuration();
        ASSERT_TRUE(config) << config.error().what();
        ASSERT_TRUE((*config)->set("allowAdminCommands", false));
        auto server = UniverseServer::create(**root, (*root)->to_storage_path("universe"));
        ASSERT_TRUE(server) << server.error().what();
        auto processor = CommandProcessor::create(**root, **server);
        ASSERT_TRUE(processor) << processor.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*processor)->close()); });
        auto expectReply = [](std::expected<ServerCommandResult, StarException> result,
                              std::string_view expected) {
            ASSERT_TRUE(result) << result.error().what();
            ASSERT_TRUE(std::holds_alternative<String>(*result));
            EXPECT_EQ(std::get<String>(*result).utf8(), expected);
        };
        auto user = [&](String const& name, String const& args) {
            return (*processor)->user_command(1, name, args);
        };
        auto admin = [&](String const& name, String const& args) {
            return (*server)->admin_command(name, args);
        };

        // Point queries consult even the admin categories, but stop on the first match.
        // The absent final category is not needed for a non-admin's summary either.
        expectReply(user("HeLp", "topic"), "first");
        expectReply(user("help", "mod"), "patched command");
        expectReply(user("help", "secret"), "admin topic");
        expectReply(user("help", ""), "Basic: /help, /topic, /z\nMod: /mod, /topic\nfooter");
        EXPECT_FALSE(admin("help", ""));
        expectReply(user("SpAwNiTeM", ""), "Admin commands disabled on this server.");
        expectReply(user("eval", ""),
                    "The execute server script command can only be used locally.");
        expectReply(user("entityeval", ""),
                    "The execute server entity script command can only be used locally.");
        ASSERT_TRUE((*config)->set("allowAdminCommands", true));
        ASSERT_TRUE((*config)->set("allowAdminCommandsFromAnyone", false));
        expectReply(user("spawnitem", ""), "Insufficient privileges to spawn items.");
        expectReply(user("disablespawning", ""),
                    "Insufficient privileges to disable world spawning.");
        expectReply(user("whereami", ""), "Your current location is Nowhere");
        expectReply(user("whereis", "@nobody"), "Your current location is Nowhere");
        expectReply(admin("WHEREAMI", "@nobody"), "No user with specifier @nobody found.");
        expectReply(admin("WhereIs", "@nobody"), "No user with specifier @nobody found.");
        expectReply(admin("LuaProbe", R"('first two' '' three)"), "LuaProbe:first two||three");

        expectReply(admin("TiMeWaRp", ""), "Not enough arguments to /timewarp");
        expectReply(admin("timewarp", "later"),
                    "Could not parse the argument later as a time adjustment");
        expectReply(admin("timewarp", "-0"), "You suck at time travel.");
        expectReply(admin("timewarp", "-1"), "Great Scott! We can't go back in time!");
        expectReply(admin("timewarp", "-1 please"), "And then a step to the right...");
        expectReply(admin("timewarp", "1"), "It's just a jump to the left...");
        expectReply(admin("enablespawning", ""), "enabling monster spawning failed");
        expectReply(admin("disablespawning", ""), "disabling monster spawning failed");
        expectReply(admin("spawnitem", "probe 1 ["), "Could not parse item parameters");
        expectReply(admin("spawnitem", "probe invalid"), "Could not load item 'probe'");
        expectReply(admin("spawntreasure", "probe invalid"), "Could not load item 'probe'");
        expectReply(admin("spawnvehicle", "probe []"), "Could not spawn vehicle");
        expectReply(admin("spawnstagehand", "probe []"),
                    "Could not spawn Stagehand of type 'probe []'");
    });

const GameTestRegistration
    UNIVERSE_DIRECTORY_LOCK("ServerTest", "DirectoryLockPrecedesLuaInit", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"add","path":"/scriptContexts/lockProbe","value":["/lock_probe.lua"]}
  ])"),
                                     File::relative_to(overlay, "universe_server.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(
    function init()
      root.setConfiguration("lockProbeCount", root.getConfiguration("lockProbeCount") + 1)
    end
  )"),
                                     File::relative_to(overlay, "lock_probe.lua")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto config = (*root)->configuration();
        ASSERT_TRUE(config) << config.error().what();
        ASSERT_TRUE((*config)->set("lockProbeCount", 0));
        ASSERT_TRUE((*config)->set("clearUniverseFiles", true));
        auto universe = (*root)->to_storage_path("universe");
        {
            auto holder = UniverseServer::create(**root, universe);
            ASSERT_TRUE(holder) << holder.error().what();
            ASSERT_EQ((*config)->get("lockProbeCount"), Json(1));
            auto contender = UniverseServer::create(**root, universe);
            ASSERT_FALSE(contender);
            EXPECT_NE(std::string_view(contender.error().what()).find("Could not acquire lock"),
                      std::string_view::npos);
            EXPECT_EQ((*config)->get("lockProbeCount"), Json(1));
        }

        // Fail after Lua init, while the directory belongs to the partially built server.
        ASSERT_TRUE((*config)->set("clearUniverseFiles", "not a boolean"));
        auto failed = UniverseServer::create(**root, universe);
        ASSERT_FALSE(failed);
        ASSERT_EQ((*config)->get("lockProbeCount"), Json(2));

        ASSERT_TRUE((*config)->set("clearUniverseFiles", false));
        auto successor = UniverseServer::create(**root, universe);
        ASSERT_TRUE(successor) << successor.error().what();
        EXPECT_EQ((*config)->get("lockProbeCount"), Json(3));
    });

const GameTestRegistration FIDELITY_SCHEDULE_INTERVALS_AND_OFFSETS(
    "ServerTest", "FidelityScheduleIntervalsAndOffsets", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        using Timing = WorldServerTestAccess::Timing;
        constexpr std::array<std::string_view, 7> NAMES{"wiringUpdate",
                                                        "liquidUpdate",
                                                        "fallingBlocksUpdate",
                                                        "blockDamageUpdate",
                                                        "worldStorageTick",
                                                        "worldStorageGenerate",
                                                        "environmentUpdate"};
        JsonObject medium;
        for (std::size_t i = 0; i < NAMES.size(); ++i)
            medium[NAMES[i]] = JsonArray{Json(i + 2), Json(i + 1)};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", std::move(medium)}});

        // The production thread selects fidelity each tick, even while paused.
        // Each configured interval is returned unchanged for elapsed-time consumers.
        for (std::uint64_t step = 0; step < 32; ++step) {
            ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
            for (std::size_t i = 0; i < NAMES.size(); ++i) {
                auto scheduled =
                    WorldServerTestAccess::schedule(*world, static_cast<Timing>(i), step);
                ASSERT_TRUE(scheduled) << scheduled.error().what();
                std::optional<unsigned> expected;
                if ((step + i + 1) % (i + 2) == 0)
                    expected = static_cast<unsigned>(i + 2);
                EXPECT_EQ(*scheduled, expected) << NAMES[i] << " step " << step;
            }
        }

        // Keep the original unsigned step/offset wraparound arithmetic.
        auto step = std::numeric_limits<std::uint64_t>::max();
        auto scheduled = WorldServerTestAccess::schedule(*world, Timing::Wiring, step);
        ASSERT_TRUE(scheduled) << scheduled.error().what();
        EXPECT_EQ(*scheduled, std::optional<unsigned>(2));
    });

const GameTestRegistration FIDELITY_SCHEDULE_CONFIGURATION_CHANGES(
    "ServerTest", "FidelityScheduleConfigurationChanges", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        using Timing = WorldServerTestAccess::Timing;
        using Limit = WorldServerTestAccess::Limit;
        auto settings = Json::parse(R"({
    "medium": {"blockDamageUpdate":[3,1], "worldStorageTick":[5,2],
      "liquidEngineBackgroundProcessingLimit":7},
    "high": {"blockDamageUpdate":[2,0], "worldStorageTick":[4,0],
      "liquidEngineBackgroundProcessingLimit":11, "worldStorageGenerationLevelLimit":13}
  })");
        ASSERT_TRUE(settings) << settings.error().what();
        WorldServerTestAccess::set_configuration(*world, *settings);
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto damage = WorldServerTestAccess::schedule(*world, Timing::BlockDamage, 2);
        auto storageTick = WorldServerTestAccess::schedule(*world, Timing::StorageTick, 3);
        ASSERT_TRUE(damage);
        ASSERT_TRUE(storageTick);
        EXPECT_EQ(*damage, std::optional<unsigned>(3));
        EXPECT_EQ(*storageTick, std::optional<unsigned>(5));
        auto liquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
        auto generation = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
        ASSERT_TRUE(liquid);
        ASSERT_TRUE(generation);
        EXPECT_EQ(*liquid, std::optional<std::uint64_t>(7));
        EXPECT_FALSE(*generation);  // Missing optional limits are successful cached values.

        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::High));
        damage = WorldServerTestAccess::schedule(*world, Timing::BlockDamage, 2);
        storageTick = WorldServerTestAccess::schedule(*world, Timing::StorageTick, 3);
        liquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
        generation = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
        ASSERT_TRUE(damage);
        ASSERT_TRUE(storageTick);
        ASSERT_TRUE(liquid);
        ASSERT_TRUE(generation);
        EXPECT_EQ(*damage, std::optional<unsigned>(2));
        EXPECT_FALSE(*storageTick);
        EXPECT_EQ(*liquid, std::optional<std::uint64_t>(11));
        EXPECT_EQ(*generation, std::optional<std::uint64_t>(13));

        // Replacing configuration without changing fidelity must invalidate both
        // schedule and optional-limit values, including cached absence.
        WorldServerTestAccess::
            set_configuration(*world,
                              JsonObject{
                                  {"high", JsonObject{{"blockDamageUpdate", JsonArray{5, 1}},
                                                      {"worldStorageTick", JsonArray{3, 0}},
                                                      {"worldStorageGenerationLevelLimit", 17}}}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::High));
        damage = WorldServerTestAccess::schedule(*world, Timing::BlockDamage, 4);
        storageTick = WorldServerTestAccess::schedule(*world, Timing::StorageTick, 3);
        liquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
        generation = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
        ASSERT_TRUE(damage);
        ASSERT_TRUE(storageTick);
        ASSERT_TRUE(liquid);
        ASSERT_TRUE(generation);
        EXPECT_EQ(*damage, std::optional<unsigned>(5));
        EXPECT_EQ(*storageTick, std::optional<unsigned>(3));
        EXPECT_FALSE(*liquid);
        EXPECT_EQ(*generation, std::optional<std::uint64_t>(17));
    });

const GameTestRegistration FIDELITY_SCHEDULE_LAZY_ERRORS(
    "ServerTest", "FidelityScheduleLazyErrors", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        using Timing = WorldServerTestAccess::Timing;
        using Limit = WorldServerTestAccess::Limit;
        auto settings = Json::parse(R"({
    "medium": {"wiringUpdate":[3,1], "liquidUpdate":[2,0],
      "environmentUpdate":"bad timing", "liquidEngineBackgroundProcessingLimit":false,
      "worldStorageGenerationLevelLimit":"bad limit"}
  })");
        ASSERT_TRUE(settings) << settings.error().what();
        WorldServerTestAccess::set_configuration(*world, *settings);
        for (unsigned tick = 0; tick < 3; ++tick)
            ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto wiring = WorldServerTestAccess::schedule(*world, Timing::Wiring, 2);
        ASSERT_TRUE(wiring);
        EXPECT_EQ(*wiring, std::optional<unsigned>(3));
        auto liquidSkipped = WorldServerTestAccess::schedule(*world, Timing::Liquid, 1);
        ASSERT_TRUE(liquidSkipped);
        EXPECT_FALSE(*liquidSkipped);

        // Selecting fidelity and using valid fields must not validate unused ones.
        // Each invalid field fails on first actual use, and failures remain retryable.
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            auto environment =
                WorldServerTestAccess::schedule(*world, Timing::Environment, attempt);
            auto liquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
            auto generation = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
            ASSERT_FALSE(environment);
            ASSERT_FALSE(liquid);
            ASSERT_FALSE(generation);
            EXPECT_TRUE(environment.error().is<JsonException>());
            EXPECT_TRUE(liquid.error().is<JsonException>());
            EXPECT_TRUE(generation.error().is<JsonException>());
        }

        // A malformed selected configuration retains the old setter error timing:
        // selecting it succeeds; accessing its first field fails.
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", false}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto firstUse = WorldServerTestAccess::schedule(*world, Timing::Wiring, 0);
        ASSERT_FALSE(firstUse);
        EXPECT_TRUE(firstUse.error().is<JsonException>());

        WorldServerTestAccess::
            set_configuration(*world,
                              JsonObject{
                                  {"medium",
                                   JsonObject{{"environmentUpdate", JsonArray{4, 1}},
                                              {"liquidEngineBackgroundProcessingLimit", 19},
                                              {"worldStorageGenerationLevelLimit", Json()}}}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto repaired = WorldServerTestAccess::schedule(*world, Timing::Environment, 3);
        auto repairedLiquid = WorldServerTestAccess::limit(*world, Limit::Liquid);
        auto repairedGeneration = WorldServerTestAccess::limit(*world, Limit::StorageGenerate);
        ASSERT_TRUE(repaired);
        ASSERT_TRUE(repairedLiquid);
        ASSERT_TRUE(repairedGeneration);
        EXPECT_EQ(*repaired, std::optional<unsigned>(4));
        EXPECT_EQ(*repairedLiquid, std::optional<std::uint64_t>(19));
        EXPECT_FALSE(*repairedGeneration);
    });

const GameTestRegistration FIDELITY_SCHEDULE_FIRST_ERROR_ORDER(
    "ServerTest", "FidelityScheduleFirstErrorOrder", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        world->set_spawning_enabled(false);
        unsigned triggered = 0;
        world->timer(0, [&](World&) -> std::expected<void, StarException> {
            ++triggered;
            return {};
        });

        JsonObject medium{{"liquidUpdate", "bad timing"},
                          {"liquidEngineBackgroundProcessingLimit", false}};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto missingWiring = world->update(0.025f);
        auto expectedWiring = Json(medium).get("wiringUpdate");
        ASSERT_FALSE(missingWiring);
        ASSERT_FALSE(expectedWiring);
        EXPECT_EQ(missingWiring.error().what(), expectedWiring.error().what());
        EXPECT_EQ(world->current_step(), 1u);
        EXPECT_EQ(triggered, 1u);  // Earlier timer effects survive the scheduling failure.

        medium["wiringUpdate"] = JsonArray{1, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto malformedLiquid = world->update(0.025f);
        auto expectedLiquid = json_to_vec2u(Json("bad timing"));
        ASSERT_FALSE(malformedLiquid);
        ASSERT_FALSE(expectedLiquid);
        EXPECT_EQ(malformedLiquid.error().what(), expectedLiquid.error().what());
        EXPECT_EQ(world->current_step(), 2u);
        EXPECT_EQ(triggered, 1u);

        medium["liquidUpdate"] = JsonArray{1, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto malformedLimit = world->update(0.025f);
        auto expectedLimit = Json(false).opt_uint();
        ASSERT_FALSE(malformedLimit);
        ASSERT_FALSE(expectedLimit);
        EXPECT_EQ(malformedLimit.error().what(), expectedLimit.error().what());
        EXPECT_EQ(world->current_step(), 3u);

        // On step 4 this liquid interval does not run: its invalid limit must not
        // mask the missing falling-block timing that is actually used next.
        medium["liquidUpdate"] = JsonArray{3, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto missingFalling = world->update(0.025f);
        auto expectedFalling = Json(medium).get("fallingBlocksUpdate");
        ASSERT_FALSE(missingFalling);
        ASSERT_FALSE(expectedFalling);
        EXPECT_EQ(missingFalling.error().what(), expectedFalling.error().what());
        EXPECT_EQ(world->current_step(), 4u);
        EXPECT_EQ(triggered, 1u);
    });

namespace {

struct PlantEffectSink : NullRenderCallback {
    std::expected<void, StarException> add_particle(Particle&& particle) override {
        if (rejectAt == accepted.size()) {
            rejectAt.reset();
            rejectedParticle = particle.position;
            return std::unexpected(StarException("Reject plant particle"));
        }
        accepted += 'p';
        particles.push_back(particle.position);
        return {};
    }

    std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance> audio) override {
        if (rejectAt == accepted.size()) {
            rejectAt.reset();
            rejectedAudio = std::move(audio);
            return std::unexpected(StarException("Reject plant sound"));
        }
        accepted += 'a';
        sounds.push_back(std::move(audio));
        return {};
    }

    std::optional<std::size_t> rejectAt;
    std::optional<Vec2F> rejectedParticle;
    std::shared_ptr<AudioInstance> rejectedAudio;
    std::string accepted;
    List<Vec2F> particles;
    List<std::shared_ptr<AudioInstance>> sounds;
};

std::expected<std::unique_ptr<Root>, StarException>
plant_test_root(GameTest& fixture, String const& directory, String const& overlay) {
    auto settings = fixture.root_settings();
    if (!overlay.empty())
        settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    return Root::create(std::move(settings));
}

Plant::PlantPiece plant_drop_piece(String image = "/items/materials/dirt.png") {
    Plant::PlantPiece piece;
    piece.image = std::move(image);
    piece.kind = Plant::Stem;
    piece.structuralSegment = true;
    piece.spaces.add({0, 0});
    return piece;
}

Json plant_test_sounds() {
    return JsonArray{JsonObject{{"file", "/sfx/interface/voice_on.ogg"}}};
}

Json plant_test_particles(float density) {
    return JsonObject{{"density", density}, {"options", JsonArray{JsonObject{{"type", "ember"}}}}};
}

const GameTestRegistration PLANT_ITEM_DELIVERY(
    "PlantDrop", "RetriesSecondNativeItemPublicationAndPreservesSaplingAndRng",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = plant_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        ASSERT_TRUE((*root)->item_database());
        ASSERT_TRUE((*root)->image_metadata_database());
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        Vec2F origin(1024, 1024);
        Json config =
            JsonObject{{"drops",
                        JsonArray{JsonArray{JsonObject{{"item", "dirtmaterial"}, {"count", 7}},
                                            JsonObject{{"item", "sapling"}, {"count", 2}}}}},
                       {"sounds", JsonObject{{"breakTree", plant_test_sounds()},
                                             {"hitGround", plant_test_sounds()}}}};
        // Vanilla's builder treats the empty string as a named foliage in Lua.
        // Use its stock stem/foliage pair, but distinguish both authored hue shifts.
        Json saplingConfig = JsonObject{{"stemName", "pineytree"},
                                        {"stemHueShift", 12},
                                        {"foliageName", "pinefoliage"},
                                        {"foliageHueShift", 31}};
        std::array<Vec2F, 2> baselinePositions;
        std::uint64_t baselineRng = 0;
        for (bool rejectSecond : {false, true}) {
            auto ids = WorldServerTestAccess::limit_entity_ids(world, 500, 502);
            auto drop = PlantDrop::create(**root, {plant_drop_piece()}, origin, {}, "plant test",
                                          true, config, {}, saplingConfig, true, 0);
            ASSERT_TRUE(drop) << drop.error().what();
            ASSERT_TRUE(world.add_entity(*drop, 500));
            if (rejectSecond) {
                auto filler = PlantDrop::create(**root, {plant_drop_piece()}, origin, {}, "filler",
                                                true, {}, {}, {}, false, 0);
                ASSERT_TRUE(filler);
                ASSERT_TRUE(world.add_entity(*filler, 502));
            }
            (*root)->random().seed(0x5a5011);
            auto landed = (*drop)->update(5001.0f, 1);
            if (rejectSecond) {
                ASSERT_FALSE(landed);
                EXPECT_EQ((*drop)->should_destroy(), false);
                auto rejectedStore = (*drop)->net_store();
                auto rejectedState = (*drop)->snapshot_net_state();
                ASSERT_TRUE(rejectedStore && rejectedState);
                auto observed = PlantDrop::create(**root, *rejectedStore);
                ASSERT_TRUE(observed);
                ASSERT_TRUE((*observed)->read_net_state(rejectedState->first));
                EXPECT_EQ((*observed)->should_destroy(), false);
                // The first drop is present while the second still owns its retry slot.
                ASSERT_TRUE(as<ItemDrop>(world.entity(501)));
                ASSERT_TRUE(world.remove_entity(502, false));
                ASSERT_TRUE((*drop)->update(1.0f / 60, 2));
            } else {
                ASSERT_TRUE(landed) << landed.error().what();
            }
            EXPECT_EQ((*drop)->should_destroy(), true);
            ASSERT_TRUE((*drop)->update(1.0f / 60, 3));
            ASSERT_EQ(world.entity_ids().size(), 3u);
            auto dirt = as<ItemDrop>(world.entity(501));
            auto sapling = as<ItemDrop>(world.entity(502));
            ASSERT_TRUE(dirt && dirt->item() && sapling && sapling->item());
            auto dirtItem = dirt->item()->descriptor();
            auto saplingItem = sapling->item()->descriptor();
            EXPECT_EQ(dirtItem.name(), String("dirtmaterial"));
            EXPECT_EQ(dirtItem.count(), 7u);
            EXPECT_EQ(saplingItem.name(), String("sapling"));
            EXPECT_EQ(saplingItem.count(), 2u);
            EXPECT_EQ(saplingItem.parameters().get_string("stemName"), String("pineytree"));
            EXPECT_EQ(saplingItem.parameters().get_string("foliageName"), String("pinefoliage"));
            EXPECT_EQ(saplingItem.parameters().get_int("stemHueShift"), 12);
            EXPECT_EQ(saplingItem.parameters().get_int("foliageHueShift"), 31);
            std::array positions{dirt->position(), sapling->position()};
            auto nextRng = (*root)->random().next_u64();
            if (rejectSecond) {
                EXPECT_EQ(positions, baselinePositions);
                EXPECT_EQ(nextRng, baselineRng);
            } else {
                baselinePositions = positions;
                baselineRng = nextRng;
            }

            auto store = (*drop)->net_store();
            auto state = (*drop)->snapshot_net_state();
            ASSERT_TRUE(store && state);
            auto replica = PlantDrop::create(**root, *store);
            ASSERT_TRUE(replica);
            ASSERT_TRUE((*replica)->read_net_state(state->first));
            PlantEffectSink sink;
            ASSERT_TRUE((*replica)->collect_render_events(sink));
            EXPECT_TRUE(sink.accepted.empty()) << "late join replayed a completed event";
        }

        Json invalid = JsonObject{
            {"drops", JsonArray{JsonArray{JsonObject{{"item", "sapling"}, {"count", -1}}}}}};
        auto negative = PlantDrop::create(**root, {plant_drop_piece()}, origin, {}, "negative",
                                          true, invalid, {}, {}, true, 0);
        ASSERT_TRUE(negative);
        ASSERT_TRUE(world.add_entity(*negative));
        auto rejected = (*negative)->update(5001, 1);
        ASSERT_FALSE(rejected);
        EXPECT_NE(std::string_view(rejected.error().what()).find("negative"),
                  std::string_view::npos);
        EXPECT_EQ((*negative)->should_destroy(), false);
        EXPECT_EQ(world.entity_ids().size(), 1u);
    });

const GameTestRegistration PLANT_EFFECT_DELIVERY(
    "PlantDrop", "FallingAndStandingEffectsRetryOnlyRejectedOutput", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = plant_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        ASSERT_TRUE((*root)->particle_database());
        ASSERT_TRUE((*root)->image_metadata_database());
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });

        Vec2I tile(1024, 1024);
        String image = "/items/materials/dirt.png";
        Json bursts =
            JsonObject{{"particles", JsonObject{{"breakTree", plant_test_particles(0.5f)},
                                                {"damageTree", plant_test_particles(2.0f)}}},
                       {"sounds", JsonObject{{"breakTree", plant_test_sounds()},
                                             {"damageTree", plant_test_sounds()}}}};
        Json standingStore =
            JsonObject{{"tilePosition", json_from_vec2i(tile)},
                       {"ceiling", false},
                       {"ephemeral", false},
                       {"fallsWhenDead", false},
                       {"descriptions", JsonObject{{"description", "standing test"}}},
                       {"stemDropConfig", bursts},
                       {"foliageDropConfig", JsonObject{}},
                       {"saplingDropConfig", JsonObject{}},
                       {"tileDamageParameters",
                        JsonObject{{"damageFactors", JsonObject{}}, {"damageRecovery", 0}}},
                       {"pieces", JsonArray{JsonObject{{"image", image},
                                                       {"offset", JsonArray{0, 0}},
                                                       {"rotationType", "dontRotate"},
                                                       {"rotationOffset", 0},
                                                       {"structuralSegment", true},
                                                       {"kind", static_cast<int>(Plant::Stem)},
                                                       {"segmentIdx", 0},
                                                       {"flip", false}}}}};

        for (bool standing : {false, true}) {
            std::string baselineTrace;
            List<Vec2F> baselineParticles;
            std::uint64_t baselineRng = 0;
            for (auto rejectAt :
                 std::array<std::optional<std::size_t>, 3>{std::nullopt, standing ? 1u : 2u,
                                                           standing ? 2u : 1u}) {
                std::shared_ptr<Entity> entity;
                if (standing) {
                    auto plant = Plant::create(**root, standingStore);
                    ASSERT_TRUE(plant) << plant.error().what();
                    ASSERT_TRUE((*plant)->init(world, 500, EntityMode::Master));
                    ASSERT_TRUE(
                        (*plant)->damage_tiles({tile}, Vec2F(tile),
                                               TileDamage{TileDamageType::Blockish, 0.25f}));
                    entity = std::move(*plant);
                } else {
                    auto drop =
                        PlantDrop::create(**root, {plant_drop_piece(image)}, Vec2F(tile), {},
                                          "falling test", true, bursts, bursts, {}, true, 0);
                    ASSERT_TRUE(drop);
                    entity = std::move(*drop);
                }
                (*root)->random().seed(0x115011);
                PlantEffectSink sink;
                sink.rejectAt = rejectAt;
                auto collected = entity->collect_render_events(sink);
                if (rejectAt) {
                    ASSERT_FALSE(collected);
                    ASSERT_EQ(sink.accepted.size(), *rejectAt);
                    auto particleIndex = sink.particles.size();
                    auto audioIndex = sink.sounds.size();
                    ASSERT_TRUE(entity->collect_render_events(sink));
                    if (sink.rejectedParticle) {
                        ASSERT_LT(particleIndex, sink.particles.size());
                        EXPECT_EQ(sink.particles[particleIndex], *sink.rejectedParticle);
                    } else {
                        ASSERT_TRUE(sink.rejectedAudio);
                        ASSERT_LT(audioIndex, sink.sounds.size());
                        EXPECT_EQ(sink.sounds[audioIndex], sink.rejectedAudio);
                    }
                } else {
                    ASSERT_TRUE(collected) << collected.error().what();
                }
                auto nextRng = (*root)->random().next_u64();
                if (rejectAt) {
                    EXPECT_EQ(sink.accepted, baselineTrace);
                    EXPECT_EQ(sink.particles, baselineParticles);
                    EXPECT_EQ(nextRng, baselineRng);
                } else {
                    ASSERT_TRUE(sink.accepted.starts_with(standing ? "ppa" : "aapp"));
                    baselineTrace = sink.accepted;
                    baselineParticles = sink.particles;
                    baselineRng = nextRng;
                }
                ASSERT_TRUE(entity->collect_render_events(sink));
                EXPECT_EQ(sink.accepted, baselineTrace);
                if (standing)
                    ASSERT_TRUE(entity->uninit());
            }
        }
    });

const GameTestRegistration PLANT_PARTICLE_BUDGET(
    "PlantDrop", "SparseSamplesResumeAndTransparentOrInvalidInputsTerminate",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        constexpr unsigned WIDTH_IN_TILES = 16;
        for (bool opaqueEdge : {false, true}) {
            Image image(WIDTH_IN_TILES * TILE_PIXELS, TILE_PIXELS, PixelFormat::RGBA32);
            for (unsigned y = 0; y < TILE_PIXELS; ++y)
                for (unsigned x = 0; x < WIDTH_IN_TILES * TILE_PIXELS; ++x)
                    ASSERT_TRUE(
                        image.set(x, y,
                                  Vec4B(255, 255, 255, opaqueEdge && x < TILE_PIXELS ? 255 : 0)));
            Buffer png;
            ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
            auto name = opaqueEdge ? String("plant-sparse.png") : String("plant-transparent.png");
            ASSERT_TRUE(File::write_file(png.take_data(), File::relative_to(overlay, name)));
        }
        auto root = plant_test_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        ASSERT_TRUE((*root)->particle_database());
        ASSERT_TRUE((*root)->image_metadata_database());

        auto createDrop = [&](String image, float density) {
            Json config =
                JsonObject{{"particles", JsonObject{{"breakTree", plant_test_particles(density)}}}};
            return PlantDrop::create(**root, {plant_drop_piece(std::move(image))}, {}, {}, "sparse",
                                     true, config, {}, {}, false, 0);
        };
        // Select a deterministic stream whose first hit cannot fit the initial tick.
        std::optional<std::uint64_t> sparseSeed;
        for (std::uint64_t seed = 0; seed < 64 && !sparseSeed; ++seed) {
            RandomSource sample(seed);
            for (std::size_t attempt = 1; attempt <= 1024; ++attempt) {
                auto x = sample.normal_float(WIDTH_IN_TILES / 8.0f, 0);
                auto y = sample.normal_float(1.0f / 8.0f, 0);
                ASSERT_TRUE(x && y);
                float tileX = WIDTH_IN_TILES / 2.0f + *x;
                float tileY = 0.5f + *y;
                if (tileX >= 0 && tileX < 1 && tileY >= 0 && tileY < 1) {
                    if (attempt > 256)
                        sparseSeed = seed;
                    break;
                }
            }
        }
        ASSERT_TRUE(sparseSeed);
        PlantEffectSink sink;
        auto sparse = createDrop("/plant-sparse.png", WIDTH_IN_TILES);
        ASSERT_TRUE(sparse);
        (*root)->random().seed(*sparseSeed);
        ASSERT_TRUE((*sparse)->collect_render_events(sink));
        EXPECT_TRUE(sink.accepted.empty());
        for (auto tick = 0; tick != 4; ++tick)
            ASSERT_TRUE((*sparse)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "p");
        auto transparent = createDrop("/plant-transparent.png", WIDTH_IN_TILES);
        ASSERT_TRUE(transparent);
        ASSERT_TRUE((*transparent)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "p");

        for (float divisor : {0.0f, -1.0f, 1.0e-20f}) {
            auto invalid = createDrop("/plant-sparse.png", divisor);
            ASSERT_TRUE(invalid);
            EXPECT_FALSE((*invalid)->collect_render_events(sink));
        }
        EXPECT_EQ(sink.accepted, "p");
    });

}  // namespace
