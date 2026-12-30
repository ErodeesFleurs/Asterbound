#include <cstdio>
import star.buffer;
import star.json_extra;
import star.json;
import star.json_codec;
import star.xx_hash;
import star.data_stream_extra;
import star.compression;
import star.either;
import star.ordered_map;
import star.rect;
import star.poly;
import star.vector;
import star.game_types;
import star.message_types;
import star.entity_message_promise_queue;
import star.material_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.data_stream_devices;
import star.file;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.id_map;
import star.casting;
import star.image;
import star.string;
import star.strong_typedef;
import star.rpc_promise;
import star.set;
import star.worker_pool;
import star.execution;
import star.simulation_batches;

import std;
import star.byte_array;
import star.format;
import star.sector_array_2d;
import star.net_compatibility;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.ordered_set;
import star.map;

import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.mixer;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.lua_root;
import star.tile_sector_array;
import star.collision_block;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.status_controller;
import star.networked_animator;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.world;
import star.world_impl;
import star.liquid_types;
import star.tile_damage;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.chat_types;
import star.uuid;
import star.warping;
import star.wiring;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.biome;
import star.versioning_database;
import star.world_storage;
import star.world_replay;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.net_packet_socket;
import star.cellular_light_array;
import star.cellular_lighting;
import star.cellular_liquid;
import star.lua_components;
import star.drawable;
import star.entity_rendering_types;
import star.entity_rendering;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_client_state;
import star.interpolation_tracker;
import star.spawn_type_database;
import star.spawner;
import star.world_server;
import star.simulation_graph;
import star.world_actor;
import star.world_server_thread;
import star.owner_scheduler;
import star.task;
import star.projectile;
import star.projectile_database;
import star.stagehand;
import star.material_database;
import star.world_structure;
import star.world_template;
import star.terrain_database;
import star.terrain_cache;
import star.entity_factory;
import star.actor_movement_controller;
import star.humanoid;
import star.monster;
import star.monster_database;
import star.npc;
import star.npc_database;
import star.player;
import star.player_factory;
import star.test_client_world;
import star.test_world_server;
import star.entity_map;
import star.movement_controller;
import star.universe_client;
import star.universe_settings;
import star.world_client;

#include "gtest/gtest.h"

import star.celestial_database;

import star.algorithm;
import star.game_test;
using namespace Star;

namespace {

struct GeometryProbePiece {
    String image;
    float x = 0;
};

Json geometry_probe_store(Vec2I position, bool ceiling,
                          std::span<GeometryProbePiece const> pieces) {
    JsonArray serialized;
    for (auto const& piece : pieces) {
        serialized.emplace_back(JsonObject{
            {"image", piece.image},
            {"offset", JsonArray{piece.x, 0}},
            {"rotationType", "dontRotate"},
            {"rotationOffset", 0},
            {"structuralSegment", true},
            {"kind", static_cast<int>(Plant::Stem)},
            {"segmentIdx", 0},
            {"flip", false},
        });
    }
    return JsonObject{
        {"tilePosition", json_from_vec2i(position)},
        {"ceiling", ceiling},
        {"ephemeral", false},
        {"stemDropConfig", JsonObject{}},
        {"foliageDropConfig", JsonObject{}},
        {"saplingDropConfig", JsonObject{}},
        {"descriptions", JsonObject{{"description", "geometry probe"}}},
        {"fallsWhenDead", false},
        {"tileDamageParameters",
         JsonObject{{"damageFactors", JsonObject{}}, {"damageRecovery", 0}}},
        {"pieces", std::move(serialized)},
    };
}

std::expected<ByteArray, StarException>
geometry_probe_delta(std::span<GeometryProbePiece const> pieces, bool truncate = false) {
    auto payload = DataStreamBuffer::
        serialize_container(pieces,
                            [](DataStream& stream, GeometryProbePiece const& piece)
                                -> std::expected<void, StarException> {
                                if (auto result = stream.write(piece.image); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(piece.x); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(0.0f); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(Plant::DontRotate); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(0.0f); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(true); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(Plant::Stem); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(0); !result)
                                    return std::unexpected(std::move(result.error()));
                                return stream.write(false);
                            });
    if (!payload)
        return std::unexpected(std::move(payload.error()));
    if (truncate)
        payload->resize(payload->size() - 1);

    DataStreamBuffer delta;
    if (auto result = delta.write(false); !result)
        return std::unexpected(std::move(result.error()));
    // Plant's second net element is the serialized piece list.
    if (auto result = delta.write_vlq_u(2); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = delta.write(*payload); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = delta.write_vlq_u(0); !result)
        return std::unexpected(std::move(result.error()));
    return delta.take_data();
}

const GameTestRegistration PLANT_GEOMETRY(
    "PlantGeometry", "RescansReplaceShapeAndRetryFailedPayloads", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto writePng = [&](String const& filename, unsigned tilesWide) {
            unsigned width = TILE_PIXELS * tilesWide;
            Image image(width, TILE_PIXELS, PixelFormat::RGBA32);
            for (unsigned y = 0; y < TILE_PIXELS; ++y)
                for (unsigned x = 0; x < width; ++x)
                    ASSERT_TRUE(image.set(x, y, Vec4B(12, 34, 56, 255)));
            Buffer png;
            ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
            ASSERT_TRUE(File::write_file(png.take_data(), File::relative_to(overlay, filename)));
        };
        ASSERT_NO_FATAL_FAILURE(writePng("plant-geometry-wide.png", 3));
        ASSERT_NO_FATAL_FAILURE(writePng("plant-geometry-narrow.png", 1));
        std::array const repairNames{String("plant-geometry-floor.png"),
                                     String("plant-geometry-ceiling.png")};
        for (auto const& name : repairNames)
            ASSERT_TRUE(File::write_file(String("not a PNG"), File::relative_to(overlay, name)));

        auto settings = private_root_settings(fixture.root_settings(), *directory, overlay);
        settings.assetsSettings.missingImage = {};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        Vec2I const position(1024, 1024);
        ASSERT_TRUE(world->generate_region(RectI::with_size(position - Vec2I(4, 4), Vec2I(9, 9))));
        auto materials = (*root)->content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();

        std::array const wide{GeometryProbePiece{"/plant-geometry-wide.png"}};
        std::array const narrow{GeometryProbePiece{"/plant-geometry-narrow.png"}};
        auto narrowDelta = geometry_probe_delta(narrow);
        ASSERT_TRUE(narrowDelta) << narrowDelta.error().what();

        for (bool ceiling : {false, true}) {
            SCOPED_TRACE(ceiling);
            auto const& repairName = repairNames[ceiling ? 1 : 0];
            std::array const repair{
                GeometryProbePiece{narrow.front().image, 1},
                GeometryProbePiece{String("/") + repairName, 2},
            };
            auto badDelta = geometry_probe_delta(repair);
            auto truncatedDelta = geometry_probe_delta(repair, true);
            ASSERT_TRUE(badDelta && truncatedDelta);

            auto wideStore = geometry_probe_store(position, ceiling, wide);
            auto badStore = geometry_probe_store(position, ceiling, repair);
            auto master = Plant::create(**root, wideStore);
            ASSERT_TRUE(master) << master.error().what();
            EXPECT_FALSE(Plant::create(**root, badStore));
            auto netStore = (*master)->net_store();
            ASSERT_TRUE(netStore) << netStore.error().what();
            auto shortStore = *netStore;
            shortStore.resize(shortStore.size() - 1);
            EXPECT_FALSE(Plant::create(**root, shortStore));
            auto fromNetwork = Plant::create(**root, *netStore);
            ASSERT_TRUE(fromNetwork) << fromNetwork.error().what();
            auto& plant = **fromNetwork;
            ASSERT_TRUE(plant.init(*world, 1234, EntityMode::Slave));

            int const rootY = ceiling ? 1 : -1;
            auto expectGeometry = [&](List<Vec2I> const& spaces, List<Vec2I> const& roots,
                                      float maxX) {
                EXPECT_EQ(plant.spaces(), spaces);
                EXPECT_EQ(plant.roots(), roots);
                EXPECT_EQ(plant.interactive_bound_box(), RectF(0, 0, maxX, 0));
                EXPECT_EQ(plant.meta_bound_box(), RectF(-1, -1, maxX + 2, 2));
            };
            expectGeometry({{0, 0}, {1, 0}, {2, 0}}, {{0, rootY}, {1, rootY}, {2, rootY}}, 2);
            for (auto const& rootPosition : plant.roots()) {
                auto tile = world->modify_server_tile(position + rootPosition, true);
                ASSERT_TRUE(tile && *tile);
                (*tile)->get().foreground = *dirt;
            }
            for (int attempt = 0; attempt < 2; ++attempt) {
                ASSERT_TRUE(plant.read_net_state(*narrowDelta));
                expectGeometry({{0, 0}}, {{0, rootY}}, 0);
            }
            auto oldSupport = world->modify_server_tile(position + Vec2I(2, rootY), true);
            ASSERT_TRUE(oldSupport && *oldSupport);
            (*oldSupport)->get().foreground = EMPTY_MATERIAL_ID;
            auto broken = plant.check_broken();
            ASSERT_TRUE(broken) << broken.error().what();
            EXPECT_FALSE(*broken);

            EXPECT_FALSE(plant.read_net_state(*truncatedDelta));
            expectGeometry({{0, 0}}, {{0, rootY}}, 0);
            EXPECT_FALSE(plant.read_net_state(ByteArray{}));
            ASSERT_TRUE(plant.read_net_state(*narrowDelta));

            EXPECT_FALSE(plant.read_net_state(*badDelta));
            expectGeometry({{0, 0}}, {{0, rootY}}, 0);
            auto retained = plant.pieces();
            ASSERT_EQ(retained.size(), 1u);
            EXPECT_EQ(retained.front().image, narrow.front().image);
            EXPECT_EQ(retained.front().offset, Vec2F(0, 0));
            EXPECT_EQ(retained.front().imageSize, Vec2U(TILE_PIXELS, TILE_PIXELS));
            EXPECT_FALSE(plant.read_net_state(ByteArray{}));

            ASSERT_NO_FATAL_FAILURE(writePng(repairName, 1));
            ASSERT_TRUE((*root)->hot_reload());
            auto reapplied = ceiling ? plant.update(0.0f, 1) : plant.read_net_state(ByteArray{});
            ASSERT_TRUE(reapplied) << reapplied.error().what();
            expectGeometry({{0, 0}, {1, 0}, {2, 0}}, {{0, rootY}, {1, rootY}, {2, rootY}}, 2);
            EXPECT_EQ(plant.pieces().size(), 2u);
            auto restored = Plant::create(**root, badStore);
            ASSERT_TRUE(restored) << restored.error().what();
            EXPECT_EQ((*restored)->roots(), plant.roots());
        }
    });

}  // namespace

namespace {
// Hashes one tile together with its position.  The per sample hashes are
// combined order independently, so that two worlds can be compared without
// serialising all of them.
[[nodiscard]] std::expected<std::uint64_t, StarException> tile_hash(Vec2I position,
                                                                    ServerTile const& tile) {
    DataStreamBuffer buffer;
    auto positionWritten = buffer.write(position);
    if (!positionWritten)
        return std::unexpected(std::move(positionWritten.error()));
    auto tileWritten = tile.write(buffer);
    if (!tileWritten)
        return std::unexpected(std::move(tileWritten.error()));

    std::uint64_t hash = 14695981039346656037ull;
    for (auto byte : buffer.data())
        hash = (hash ^ (std::uint8_t)byte) * 1099511628211ull;
    return hash;
}

// Samples a fixed grid around the surface of a world.  Reading a tile
// generates the sector it is in, so only the sampled sectors are generated.
[[nodiscard]] std::expected<std::uint64_t, StarException> sample_world(WorldServer& world,
                                                                       float surfaceLevel) {
    std::uint64_t hash = 0;
    for (int x : {0, 128, 256, 384, 512, 640, 768, 896}) {
        for (int y = (int)surfaceLevel - 1280; y <= (int)surfaceLevel + 512; y += 128) {
            auto tile = world.get_server_tile(Vec2I(x, y));
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            auto sample = tile_hash(Vec2I(x, y), tile->get());
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            hash ^= *sample;
        }
    }
    return hash;
}
}  // namespace

namespace {
void check_world_worker_message_lifecycle(Root& root, bool workerFails) {
    auto storage = File::ephemeral_file(root.random());
    ASSERT_TRUE(storage) << storage.error().what();
    auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
    ASSERT_TRUE(world) << world.error().what();
    auto worker = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
    ASSERT_TRUE(worker) << worker.error().what();
    auto& thread = **worker;
    auto close = make_scope_exit([&] { EXPECT_TRUE(thread.close()); });
    thread.set_pause(std::make_shared<std::atomic<bool>>(true));

    auto waitFor = [](auto&& ready) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!ready()) {
            if (std::chrono::steady_clock::now() >= deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    };
    auto submit = [&](RpcPromiseKeeper<Json> keeper) {
        return thread.pass_messages({{"worldWorkerMessageFence", {}, std::move(keeper)}});
    };
    auto startAndSubmit = [&](RpcPromiseKeeper<Json> keeper) {
        // Queue before the worker can take its first batch, without racing its tick.
        return thread.execute_action(
            [&](WorldServerThread&, WorldServer&) -> std::expected<void, StarException> {
                if (auto started = thread.start(); !started)
                    return started;
                return submit(std::move(keeper));
            });
    };

    auto expectError = [](RpcPromise<Json> const& promise, String const& reason) {
        auto error = promise.error();
        ASSERT_TRUE(error) << error.error().what();
        EXPECT_EQ(*error, reason);
    };

    auto [cold, coldKeeper] = RpcPromise<Json>::make_pair();
    ASSERT_TRUE(submit(std::move(coldKeeper)));
    expectError(cold, "World server stopped");

    auto [pending, pendingKeeper] = RpcPromise<Json>::make_pair();
    if (workerFails) {
        thread.set_update_action(
            [keeper = std::move(pendingKeeper)](WorldServerThread& thread, WorldServer&) mutable
                -> std::expected<void, StarException> {
                // update_ has already taken and handled the first batch. This one can
                // only be observed by the worker's final drain.
                if (auto queued =
                        thread.pass_messages({{"worldWorkerMessageFence", {}, std::move(keeper)}});
                    !queued)
                    return queued;
                return std::unexpected(StarException("Injected world worker failure"));
            });
    }

    auto [dispatched, dispatchedKeeper] = RpcPromise<Json>::make_pair();
    ASSERT_TRUE(startAndSubmit(std::move(dispatchedKeeper)));
    ASSERT_TRUE(waitFor([&] { return dispatched.finished() == true; }));
    expectError(dispatched, "Message not handled by world");
    if (workerFails) {
        ASSERT_TRUE(waitFor([&] { return !thread.is_running(); }));
        EXPECT_TRUE(thread.server_error_occurred());
        EXPECT_FALSE(thread.is_joined());
        expectError(pending, "World server stopped");
    } else {
        ASSERT_TRUE(thread.stop());
        EXPECT_TRUE(thread.is_joined());
        EXPECT_FALSE(thread.server_error_occurred());
    }

    auto [first, firstKeeper] = RpcPromise<Json>::make_pair();
    auto [settled, settledKeeper] = RpcPromise<Json>::make_pair();
    auto [last, lastKeeper] = RpcPromise<Json>::make_pair();
    ASSERT_TRUE(settledKeeper.fulfill(Json(9)));
    auto late = thread.pass_messages({{"worldWorkerMessageFence", {}, std::move(firstKeeper)},
                                      {"worldWorkerMessageFence", {}, std::move(settledKeeper)},
                                      {"worldWorkerMessageFence", {}, std::move(lastKeeper)}});
    ASSERT_FALSE(late);
    EXPECT_TRUE(late.error().is<RpcPromiseException>());
    expectError(first, "World server stopped");
    auto result = settled.result();
    ASSERT_TRUE(result) << result.error().what();
    EXPECT_EQ(*result, std::optional<Json>(Json(9)));
    expectError(last, "World server stopped");

    if (workerFails) {
        ASSERT_TRUE(thread.stop());
        EXPECT_TRUE(thread.is_joined());
        EXPECT_TRUE(thread.server_error_occurred());
        thread.set_update_action({});
    }
    auto [fresh, freshKeeper] = RpcPromise<Json>::make_pair();
    ASSERT_TRUE(startAndSubmit(std::move(freshKeeper)));
    ASSERT_TRUE(waitFor([&] { return fresh.finished() == true; }));
    expectError(fresh, "Message not handled by world");
    auto simulation = thread.simulation_scheduler();
    ASSERT_TRUE(simulation);
    auto caller = std::this_thread::get_id();
    auto resumed = std::make_shared<std::atomic<bool>>(false);
    simulation->resume().start([caller, resumed, scheduler = *simulation](TaskResult<void> result) {
        EXPECT_TRUE(result);
        EXPECT_TRUE(scheduler.is_current());
        EXPECT_NE(caller, std::this_thread::get_id());
        resumed->store(true);
    });
    ASSERT_TRUE(waitFor([&] { return resumed->load(); }));
    ASSERT_TRUE(thread.close());
    EXPECT_FALSE(thread.simulation_scheduler());
    bool stopped = false;
    simulation->resume().start([&](TaskResult<void> result) {
        stopped = !result && std::holds_alternative<TaskStopped>(result.error());
    });
    EXPECT_TRUE(stopped);
    EXPECT_FALSE(thread.server_error_occurred());

    auto [afterClose, afterCloseKeeper] = RpcPromise<Json>::make_pair();
    ASSERT_TRUE(submit(std::move(afterCloseKeeper)));
    expectError(afterClose, "World server stopped");
    EXPECT_FALSE(thread.start());
    EXPECT_TRUE(thread.is_joined());
}
}  // namespace

const GameTestRegistration WORLD_ACTOR_CONCURRENT_POSTS(
    "WorldSnapshot", "ConcurrentPostsDuringReentrantWorldTurn", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world);
        auto worker = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
        ASSERT_TRUE(worker);
        auto& thread = **worker;
        auto close = make_scope_exit([&] { EXPECT_TRUE(thread.close()); });
        thread.set_pause(std::make_shared<std::atomic<bool>>(true));
        auto [first, firstKeeper] = RpcPromise<Json>::make_pair();
        auto [second, secondKeeper] = RpcPromise<Json>::make_pair();
        auto submitted =
            thread.execute_action([&](WorldServerThread& owner,
                                      WorldServer& target) -> std::expected<void, StarException> {
                if (auto started = owner.start(); !started)
                    return started;
                std::jthread producer([&] {
                    EXPECT_TRUE(owner.pass_messages({{"first", {}, std::move(firstKeeper)}}));
                });
                auto nested =
                    owner.execute_action([&](WorldServerThread& inner, WorldServer& same) {
                        EXPECT_EQ(&same, &target);
                        return inner.pass_messages({{"second", {}, std::move(secondKeeper)}});
                    });
                producer.join();
                EXPECT_FALSE(first.finished().value());
                EXPECT_FALSE(second.finished().value());
                return nested;
            });
        ASSERT_TRUE(submitted) << submitted.error().what();
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while ((!first.finished().value() || !second.finished().value()) &&
               std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ASSERT_TRUE(thread.stop());
        for (auto const& reply : {first, second}) {
            auto error = reply.error();
            ASSERT_TRUE(error);
            EXPECT_EQ(*error, "Message not handled by world");
        }
    });

const GameTestRegistration WORLD_WORKER_MESSAGE_FENCE_ON_STOP(
    "WorldSnapshot", "WorldWorkerMessageFenceOnStop",
    [](GameTest& fixture) { check_world_worker_message_lifecycle(fixture.root(), false); });

const GameTestRegistration WORLD_WORKER_MESSAGE_FENCE_ON_FAULT(
    "WorldSnapshot", "WorldWorkerMessageFenceOnFault", [](GameTest& fixture) {
        // This world deliberately logs an error; don't use the suite's error-failing log sink.
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        check_world_worker_message_lifecycle(**root, true);
    });

const GameTestRegistration TERRAIN_NAMED_SELECTOR(
    "TerrainDatabaseTest", "UnknownNamesAndSeededNamedSelectorsPreserveSampling",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"seeded","type":"perlin","function":"perlin","octaves":3,"freq":0.03,"amp":5
    })"),
                                     File::relative_to(*directory, "seeded.terrain")));
        ASSERT_TRUE(File::write_file(String(R"({"name":"badType","type":"unknown-selector-type"})"),
                                     File::relative_to(*directory, "bad.terrain")));
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        settings.assetTimeToLive = 10;
        Logger logger;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        auto database = TerrainDatabase::create(**assets);
        ASSERT_TRUE(database) << database.error().what();
        TerrainSelectorParameters parameters(fixture.root().random());
        parameters.seed = 0x123456789abcdef0ull;
        parameters.worldWidth = 2048;
        parameters.baseHeight = 128;
        auto unknown = (*database)->create_named_selector("missing-selector", parameters);
        ASSERT_FALSE(unknown);
        EXPECT_TRUE(unknown.error().is<TerrainException>());
        auto badType = (*database)->create_named_selector("badType", parameters);
        ASSERT_FALSE(badType);
        EXPECT_TRUE(badType.error().is<TerrainException>());
        auto first = (*database)->create_named_selector("seeded", parameters);
        ASSERT_TRUE(first) << first.error().what();
        auto second = (*database)->create_named_selector("seeded", parameters);
        ASSERT_TRUE(second) << second.error().what();
        auto config = (*assets)->json("/seeded.terrain");
        ASSERT_TRUE(config);
        auto direct = (*database)->create_selector_type("perlin", *config, parameters);
        ASSERT_TRUE(direct);
        EXPECT_EQ((*database)->store_selector(*first), (*database)->store_selector(*second));
        EXPECT_EQ((*first)->parameters.seed, parameters.seed);
        for (int x : {-128, 0, 37, 512, 2047}) {
            for (int y : {-64, 0, 128, 999}) {
                auto a = (*first)->get(x, y);
                auto b = (*second)->get(x, y);
                auto c = (*direct)->get(x, y);
                ASSERT_TRUE(a);
                ASSERT_TRUE(b);
                ASSERT_TRUE(c);
                EXPECT_EQ(*a, *b);
                EXPECT_EQ(*a, *c);
            }
        }
    });

const GameTestRegistration TERRAIN_CACHE_SELECTOR(
    "TerrainDatabaseTest", "CachePreservesBiasedPerlinAcrossHitsEvictionAndRestore",
    [](GameTest& fixture) {
        auto database = fixture.root().content().get<TerrainDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        TerrainSelectorParameters parameters(fixture.root().random());
        parameters.seed = 0x123456789abcdef0ull;
        parameters.worldWidth = 2048;
        parameters.baseHeight = 128;
        Json const source = JsonObject{{"type", "perlin"}, {"seedBias", 29}, {"function", "perlin"},
                                       {"octaves", 3},     {"freq", 0.03},   {"amp", 5}};
        Json const config = JsonObject{{"source", source}, {"lruCacheSize", 2}};
        auto cached = CacheSelector::create(config, parameters, **database);
        ASSERT_TRUE(cached) << cached.error().what();
        auto direct = (*database)->create_selector_type("perlin", source,
                                                        parameters.with_seed(parameters.seed + 29));
        ASSERT_TRUE(direct) << direct.error().what();

        auto expectSample = [&](TerrainSelector const& selector, Vec2I point) {
            auto sample = selector.get(point[0], point[1]);
            ASSERT_TRUE(sample) << sample.error().what();
            auto expected = (*direct)->get(point[0], point[1]);
            ASSERT_TRUE(expected) << expected.error().what();
            EXPECT_EQ(std::bit_cast<std::uint32_t>(*sample),
                      std::bit_cast<std::uint32_t>(*expected));
        };
        Vec2I const a{-128, -64};
        Vec2I const b{37, 128};
        Vec2I const c{512, 999};
        for (auto const& point : {a, b, a, c})
            ASSERT_NO_FATAL_FAILURE(expectSample(**cached, point));

        auto const& entries = std::as_const((*cached)->cache);
        EXPECT_EQ(entries.size(), 2u);
        EXPECT_TRUE(entries.find_ref(a));
        EXPECT_FALSE(entries.find_ref(b));
        EXPECT_TRUE(entries.find_ref(c));
        ASSERT_NO_FATAL_FAILURE(expectSample(**cached, b));

        auto const stored = (*database)->store_selector(*cached);
        auto restored = (*database)->load_selector(stored);
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ((*restored)->config, config);
        EXPECT_EQ((*database)->store_selector(*restored), stored);
        for (auto const& point : {a, b, a, c, b})
            ASSERT_NO_FATAL_FAILURE(expectSample(**restored, point));
    });

const GameTestRegistration TERRAIN_CACHE_VALIDATION_ORDER(
    "TerrainDatabaseTest", "CacheValidatesTypeAndBiasBeforeChildAndCapacity",
    [](GameTest& fixture) {
        auto database = fixture.root().content().get<TerrainDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        TerrainSelectorParameters const parameters(fixture.root().random());
        auto expectError = [&](Json child, std::string_view reason) {
            Json const config = JsonObject{{"source", std::move(child)}, {"lruCacheSize", "bad"}};
            auto selector = (*database)->create_selector_type("cache", config, parameters);
            ASSERT_FALSE(selector);
            EXPECT_EQ(selector.error().diagnostic_summary()->reason, reason);
        };
        ASSERT_NO_FATAL_FAILURE(expectError(JsonObject{{"type", 7}, {"seedBias", true}},
                                            "Cannot convert from int to string"));
        ASSERT_NO_FATAL_FAILURE(
            expectError(JsonObject{{"type", "invalid-child"}, {"seedBias", true}},
                        "Improper conversion to unsigned int from bool"));
        ASSERT_NO_FATAL_FAILURE(expectError(JsonObject{{"type", "invalid-child"}, {"seedBias", 1}},
                                            "Unknown terrain selector type 'invalid-child'"));
        ASSERT_NO_FATAL_FAILURE(expectError(JsonObject{{"type", "constant"}, {"value", 1}},
                                            "Improper conversion to unsigned int from string"));
    });

const GameTestRegistration TERRAIN_COMPOSITION_EXTREMA(
    "TerrainDatabaseTest", "ExtremaPreserveEmptyAndBiasedNegativeSources", [](GameTest& fixture) {
        auto database = fixture.root().content().get<TerrainDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        TerrainSelectorParameters parameters(fixture.root().random());
        parameters.seed = 0x123456789abcdef0ull;
        auto create = [&](String const& type, JsonArray sources) {
            return (*database)->create_selector_type(type,
                                                     JsonObject{{"sources", std::move(sources)}},
                                                     parameters);
        };
        auto emptyMax = create("max", {});
        ASSERT_TRUE(emptyMax) << emptyMax.error().what();
        EXPECT_EQ((*emptyMax)->get(0, 0), std::numeric_limits<float>::lowest());
        auto emptyMinMax = create("minmax", {});
        ASSERT_TRUE(emptyMinMax) << emptyMinMax.error().what();
        EXPECT_EQ((*emptyMinMax)->get(0, 0), 0.0f);

        auto source = [](int seedBias) {
            return JsonObject{{"type", "perlin"}, {"seedBias", seedBias}, {"function", "perlin"},
                              {"octaves", 3},     {"freq", 0.03},         {"amp", 2},
                              {"bias", -8}};
        };
        Json const a = source(29);
        Json const b = source(-13);
        auto directA =
            (*database)->create_selector_type("perlin", a,
                                              parameters.with_seed(parameters.seed + 29));
        ASSERT_TRUE(directA) << directA.error().what();
        auto directB =
            (*database)->create_selector_type("perlin", b,
                                              parameters.with_seed(parameters.seed - 13));
        ASSERT_TRUE(directB) << directB.error().what();
        auto max = create("max", {a, b});
        ASSERT_TRUE(max) << max.error().what();
        auto minmax = create("minmax", {a, b});
        ASSERT_TRUE(minmax) << minmax.error().what();
        auto mixed = create("minmax", {a, JsonObject{{"type", "constant"}, {"value", 1}}, b});
        ASSERT_TRUE(mixed) << mixed.error().what();
        for (int x : {-128, 37, 512}) {
            for (int y : {-64, 128, 999}) {
                auto first = (*directA)->get(x, y);
                auto second = (*directB)->get(x, y);
                ASSERT_TRUE(first) << first.error().what();
                ASSERT_TRUE(second) << second.error().what();
                ASSERT_LT(*first, 0.0f);
                ASSERT_LT(*second, 0.0f);
                EXPECT_EQ((*max)->get(x, y), std::max(*first, *second));
                EXPECT_EQ((*minmax)->get(x, y), std::min(*first, *second));
                EXPECT_EQ((*mixed)->get(x, y), 1.0f);
            }
        }
    });

const GameTestRegistration TERRAIN_CATALOG_TYPE_PRECEDENCE(
    "TerrainDatabaseTest", "CatalogReportsMalformedComposedTypeBeforeDuplicateWithFileContext",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"name":"collision","type":false})"),
                                     File::relative_to(*directory, "builtin.ridgeblocks")));
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        settings.assetTimeToLive = 10;
        Logger logger;
        for (bool malformed : {false, true}) {
            String const body{
                malformed ? std::string_view(R"({"name":"collision","type":7})")
                          : std::string_view(R"({"name":"collision","type":"unknown-type"})")};
            ASSERT_TRUE(File::write_file(body, File::relative_to(*directory, "bad.terrain")));
            auto assets =
                Assets::create(logger, root.random(), root.log_map(), settings, {*directory});
            ASSERT_TRUE(assets) << assets.error().what();
            auto database = TerrainDatabase::create(**assets);
            ASSERT_FALSE(database);
            auto const& summary = *database.error().diagnostic_summary();
            EXPECT_EQ(summary.asset, "/bad.terrain");
            EXPECT_EQ(summary.operation, "Loading terrain configuration");
            EXPECT_NE(summary.assetProvider.find((*directory).utf8()), std::string::npos);
            if (malformed) {
                EXPECT_TRUE(database.error().is<JsonException>());
                EXPECT_EQ(summary.reason, "Cannot convert from int to string");
            } else {
                EXPECT_TRUE(database.error().is<TerrainException>());
                EXPECT_EQ(summary.reason, "Duplicate composed terrain generator name 'collision'");
            }
        }
    });

const GameTestRegistration WORLD_TIMERS_PRESERVE_ORDER_AND_DEFER_REENTRANT_ACTIONS(
    "WorldTimers", "PreserveOrderAndDeferReentrantActions", [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        std::vector<int> fired;
        world->timer(0, [&](World& owner) -> std::expected<void, StarException> {
            fired.push_back(1);
            owner.timer(0, [&](World&) -> std::expected<void, StarException> {
                fired.push_back(4);
                return {};
            });
            return {};
        });
        world->timer(0.25f, [&](World&) -> std::expected<void, StarException> {
            fired.push_back(3);
            return {};
        });
        world->timer(0, [&](World&) -> std::expected<void, StarException> {
            fired.push_back(2);
            return {};
        });

        ASSERT_TRUE(world->update(0.125f));
        EXPECT_EQ(fired, (std::vector<int>{1, 2}));
        ASSERT_TRUE(world->update(0.125f));
        EXPECT_EQ(fired, (std::vector<int>{1, 2, 3, 4}));
        ASSERT_TRUE(world->update(0.125f));
        EXPECT_EQ(fired, (std::vector<int>{1, 2, 3, 4}));
    });

const GameTestRegistration
    WORLD_TIMER_FAILURE("WorldTimers", "FailedActionRetiresOnlyItsDueBatch", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });

        std::vector<std::uint64_t> steps;
        auto record = [&](World& owner) -> std::expected<void, StarException> {
            steps.push_back(owner.current_step());
            return {};
        };
        world.timer(0.25f, record);
        {
            EntityTraceScope schedule(73, "message", "scheduleProbe");
            world.timer(0, [&](World& owner) -> std::expected<void, StarException> {
                steps.push_back(owner.current_step());
                owner.timer(0, record);
                return std::unexpected(StarException("timer failed"));
            });
        }
        world.timer(0, record);
        auto failed = world.update(0.125f);
        ASSERT_FALSE(failed);
        EXPECT_NE(std::string_view(failed.error().what()).find("timer failed"),
                  std::string_view::npos);
        EXPECT_EQ(steps, (std::vector<std::uint64_t>{1}));
        EXPECT_EQ(world.last_tick().failed, TickPhase::Timers);
        auto const& trace = failed.error().diagnostic_summary()->triggers;
        ASSERT_TRUE(trace);
        ASSERT_EQ(trace->frames.size(), 2u);
        EXPECT_EQ(trace->frames.front().id, 73);
        EXPECT_EQ(trace->frames.front().detail, "scheduleProbe");
        EXPECT_EQ(trace->frames.back().operation, "timer");
        EXPECT_FALSE(capture_entity_trace());
        ASSERT_TRUE(world.update(0.125f));
        ASSERT_TRUE(world.update(0.125f));
        EXPECT_EQ(steps, (std::vector<std::uint64_t>{1, 2, 2}));
    });

const GameTestRegistration CLIENT_TIMER_TRACE_LIFETIME(
    "EntityDiagnostic", "WorldStopDiscardsPendingTimersButPreservesPriorFailure",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseClient::create(root, {}, {}, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto client = WorldClient::create(root, MIN_CLIENT_SUB_WORLD_ID, **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto& world = **client;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto worldTemplate = WorldTemplate::create(root, Vec2U{32, 32});
        ASSERT_TRUE(worldTemplate);
        auto data = (*worldTemplate)->store();
        ASSERT_TRUE(data);
        auto start = std::make_shared<WorldStartPacket>();
        start->clientId = MIN_CLIENT_CONNECTION_ID;
        start->localInterpolationMode = false;
        start->respawnInWorld = false;
        start->templateData = std::move(*data);
        ASSERT_TRUE(world.handle_incoming_packets({start}));

        auto catalog = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(catalog);
        auto source =
            (*catalog)->create_projectile("grenade", JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(source) << source.error().what();
        (*source)->set_initial_position({16, 16});
        ASSERT_TRUE(world.add_entity(*source));
        auto id = (*source)->entity_id();
        std::weak_ptr<Projectile> retired = *source;
        // A malformed replacement is still fatal: the old replica cannot
        // serve as a baseline for the incoming generation.
        auto existing = Stagehand::create(root, JsonObject{{"type", "timer-probe"}});
        ASSERT_TRUE(existing);
        auto store = (*existing)->net_store();
        auto first = (*existing)->write_net_state();
        ASSERT_TRUE(store && first);
        auto birth = std::make_shared<EntityCreatePacket>(EntityType::Stagehand, std::move(*store),
                                                          std::move(first->first), 73);
        ASSERT_TRUE(world.handle_incoming_packets({birth}));
        auto invalid =
            DataStreamBuffer::serialize(Json(JsonObject{{"clientEntityMode", "invalid"}}));
        ASSERT_TRUE(invalid);
        auto packet =
            std::make_shared<EntityCreatePacket>(EntityType::Stagehand, *invalid, ByteArray{}, 73);
        auto reject = [&](World&) { return world.handle_incoming_packets({packet}); };
        constexpr float DT = 1.0f / 60.0f;
        unsigned staleCalls = 0;
        {
            EntityTraceScope trigger(**source, "message", "oldWorld");
            world.timer(0, reject);
            world.timer(2 * DT, [&](World&) -> std::expected<void, StarException> {
                ++staleCalls;
                return {};
            });
        }
        auto old = world.update(DT);
        ASSERT_FALSE(old);
        ASSERT_TRUE(world.handle_incoming_packets({std::make_shared<WorldStopPacket>("warp")}));
        EXPECT_FALSE(world.in_world());
        EXPECT_FALSE((*source)->in_world());
        source->reset();
        EXPECT_TRUE(retired.expired());

        ASSERT_TRUE(world.handle_incoming_packets({start, birth}));
        ASSERT_TRUE(world.update(2 * DT));
        EXPECT_EQ(staleCalls, 0u);
        world.timer(0, reject);
        auto current = world.update(DT);
        ASSERT_FALSE(current);
        auto const& fresh = *current.error().diagnostic_summary();
        ASSERT_TRUE(fresh.entity);
        EXPECT_EQ(fresh.entity->id, 73);
        EXPECT_FALSE(fresh.triggers);
        EXPECT_FALSE(capture_entity_trace());

        auto const& prior = *old.error().diagnostic_summary();
        ASSERT_TRUE(prior.entity && prior.triggers);
        EXPECT_EQ(prior.entity->type, "stagehand");
        EXPECT_EQ(prior.entity->id, 73);
        EXPECT_EQ(prior.entity->stage, "netLoad");
        ASSERT_EQ(prior.triggers->frames.size(), 2u);
        auto const& origin = prior.triggers->frames.front();
        EXPECT_EQ(origin.id, id);
        EXPECT_EQ(origin.type, "projectile");
        EXPECT_EQ(origin.name, "grenade");
        EXPECT_EQ(origin.detail, "oldWorld");
        EXPECT_EQ(prior.triggers->frames.back().operation, "timer");
    });

const GameTestRegistration CELESTIAL_CHUNK_RESPONSE(
    "CelestialDatabase", "ChunkResponsePreservesWireBytesAndCachedSystems", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto path = File::relative_to(*directory, "universe.chunks");

        CelestialChunk seed;
        seed.chunkIndex = {0, -1};
        seed.constellations = {{{{0, -1}, {1, -1}}, {{1, -1}, {2, -1}}}};
        auto parameters = [&](CelestialCoordinate coordinate) {
            return CelestialParameters::create(root, coordinate, 42, coordinate.id(), JsonObject{});
        };
        Vec3I const location{0, -1, 71};
        for (int x = 0; x < 12; ++x) {
            Vec3I system{x, -1, location[2] + x};
            auto star = parameters(CelestialCoordinate(system));
            ASSERT_TRUE(star) << star.error().what();
            seed.systemParameters[system] = std::move(*star);
            seed.systemObjects[system] = {};
        }
        auto planet = parameters(CelestialCoordinate(location, 3));
        auto moon = parameters(CelestialCoordinate(location, 3, 1));
        ASSERT_TRUE(planet) << planet.error().what();
        ASSERT_TRUE(moon) << moon.error().what();
        auto& body = seed.systemObjects[location][3];
        body.planetParameters = std::move(*planet);
        body.satelliteParameters[1] = std::move(*moon);

        auto stored = seed.to_json();
        ASSERT_TRUE(stored) << stored.error().what();
        {
            auto versions = root.content().get<VersioningDatabase>();
            ASSERT_TRUE(versions) << versions.error().what();
            auto versioned = (*versions)->make_current_versioned_json("CelestialChunk", *stored);
            ASSERT_TRUE(versioned) << versioned.error().what();
            DataStreamBuffer stream;
            ASSERT_TRUE(stream.write(*versioned));
            ASSERT_TRUE(VersionedJson::write_sub_versioning(stream, *versioned));
            auto compressed = compress(stream.data());
            ASSERT_TRUE(compressed) << compressed.error().what();
            auto key = DataStreamBuffer::serialize(seed.chunkIndex);
            ASSERT_TRUE(key) << key.error().what();
            BTreeSha256Database storage(root.logger());
            ASSERT_TRUE(storage.set_content_identifier("Celestial2"));
            auto file = File::open(path, IOMode::ReadWrite);
            ASSERT_TRUE(file) << file.error().what();
            ASSERT_TRUE(storage.set_io_device(std::move(*file)));
            ASSERT_TRUE(storage.open());
            ASSERT_TRUE(storage.insert(*key, *compressed));
            ASSERT_TRUE(storage.close(true));
        }

        // Derive both legacy payloads from the same on-disk insertion order that
        // the master loads, not from the original map or the response under test.
        auto loaded = CelestialChunk::create(*stored);
        ASSERT_TRUE(loaded) << loaded.error().what();
        auto planets = loaded->systemObjects.get(location);
        ASSERT_TRUE(planets) << planets.error().what();
        DataStreamBuffer systemWire;
        ASSERT_TRUE(systemWire.write(std::uint8_t{2}));
        ASSERT_TRUE(systemWire.write(CelestialSystemObjects{location, planets->get()}));
        auto legacyChunk = *loaded;
        legacyChunk.systemObjects.clear();
        DataStreamBuffer chunkWire;
        ASSERT_TRUE(chunkWire.write(std::uint8_t{1}));
        ASSERT_TRUE(chunkWire.write(legacyChunk));

        auto database = CelestialMasterDatabase::create(root, path);
        ASSERT_TRUE(database) << database.error().what();
        auto closeDatabase = make_scope_exit([&] { EXPECT_TRUE((*database)->close()); });
        for (int pass = 0; pass < 2; ++pass) {
            auto chunk = (*database)->respond_to_request(make_left(seed.chunkIndex));
            ASSERT_TRUE(chunk) << chunk.error().what();
            ASSERT_TRUE(chunk->is_left());
            EXPECT_TRUE(chunk->left_ref().persistent);  // Not serialized.
            auto summary = DataStreamBuffer::serialize(*chunk);
            ASSERT_TRUE(summary) << summary.error().what();
            EXPECT_EQ(*summary, chunkWire.data());

            auto system = (*database)->respond_to_request(make_right(location));
            ASSERT_TRUE(system) << system.error().what();
            auto objects = DataStreamBuffer::serialize(*system);
            ASSERT_TRUE(objects) << objects.error().what();
            EXPECT_EQ(*objects, systemWire.data());
        }
    });

Json weighting_layer(int yStart, JsonArray cells, JsonArray boundaries = {}) {
    return JsonObject{{"yStart", yStart},
                      {"boundaries", std::move(boundaries)},
                      {"cells", std::move(cells)}};
}

JsonObject weighting_layout_store(Vec2U const& size, float blending, JsonArray layers,
                                  JsonArray biomes = {}, JsonArray selectors = {}) {
    return JsonObject{{"worldSize", json_from_vec2u(size)},
                      {"biomes", std::move(biomes)},
                      {"terrainSelectors", std::move(selectors)},
                      {"layers", std::move(layers)},
                      {"regionBlending", blending},
                      {"playerStartSearchRegions", JsonArray{}}};
}

Json weighting_selector(Vec2U const& size, String type, JsonObject config, int height = 0) {
    return JsonObject{{"type", std::move(type)},
                      {"config", std::move(config)},
                      {"parameters", JsonObject{{"worldWidth", size[0]},
                                                {"baseHeight", height},
                                                {"seed", 42},
                                                {"commonality", 1}}}};
}

const GameTestRegistration
    HARD_WEIGHTING_BOUNDARIES("WorldLayout", "HardWeightingOwnsBoundaries", [](GameTest& fixture) {
        auto region = [](int oceanLevel) {
            WorldRegion value;
            value.regionLiquids = {};
            value.regionLiquids.oceanLiquidLevel = oceanLevel;
            return value.to_json();
        };
        auto layout =
            WorldLayout::create(fixture.root(),
                                weighting_layout_store(Vec2U(16, 16), 0,
                                                       JsonArray{weighting_layer(0,
                                                                                 {region(1),
                                                                                  region(2)},
                                                                                 {7}),
                                                                 weighting_layer(8, {region(3)})}));
        ASSERT_TRUE(layout) << layout.error().what();
        EXPECT_TRUE((*layout)->get_weighting(0, -1).empty());

        constexpr std::array ROWS{std::array{0, 0, 0, 1},  std::array{7, 7, 7, 1},
                                  std::array{8, 7, 8, 2},  std::array{-1, 7, 15, 2},
                                  std::array{0, 8, 0, 3},  std::array{16, 8, 0, 3},
                                  std::array{-16, 8, 0, 3}};
        for (auto [x, y, expectedX, oceanLevel] : ROWS) {
            SCOPED_TRACE(::testing::Message() << x << "," << y);
            auto weighting = (*layout)->get_weighting(x, y);
            ASSERT_EQ(weighting.size(), 1u);
            EXPECT_EQ(weighting[0].xValue, expectedX);
            EXPECT_EQ(weighting[0].weight, 1.0f);
            EXPECT_EQ(weighting[0].region.get().regionLiquids.oceanLiquidLevel, oceanLevel);
        }
    });

const GameTestRegistration BLENDED_SEAM_REGION_IMAGES(
    "WorldLayout", "BlendedSeamKeepsOrderedRegionImages", [](GameTest& fixture) {
        Vec2U const size(16, 16);
        WorldRegion region;
        region.regionLiquids = {};
        region.terrainSelectorIndex = 1;
        auto lower = region.to_json();
        region.regionLiquids.oceanLiquidLevel = 1;
        auto upper = region.to_json();
        // With a quarter turn, the flat surface becomes a function of X. At the seam,
        // x=0 alone is air, but retaining the +width and -width samples makes terrain.
        auto selector =
            weighting_selector(size, "rotate",
                               {{"rotation", std::numbers::pi_v<float> / 2},
                                {"source", JsonObject{{"type", "flatSurface"}, {"flip", true}}}},
                               -3);
        auto layout =
            WorldLayout::create(fixture.root(),
                                weighting_layout_store(size, 40,
                                                       JsonArray{weighting_layer(0, {lower}),
                                                                 weighting_layer(8, {upper})},
                                                       {}, JsonArray{std::move(selector)}));
        ASSERT_TRUE(layout) << layout.error().what();
        auto weighting = (*layout)->get_weighting(16, 8);
        ASSERT_EQ(weighting.size(), 6u);
        constexpr std::array X_VALUES{0, 16, 0, 16, -16, -16};
        constexpr std::array OCEAN_LEVELS{1, 1, 0, 0, 1, 0};
        constexpr float OUTER = 0.5f - 16.0f / 40.0f;
        constexpr float SCALE = 0.5f / (0.5f + 0.5f + OUTER);
        for (std::size_t i = 0; i < weighting.size(); ++i) {
            EXPECT_EQ(weighting[i].xValue, X_VALUES[i]);
            EXPECT_EQ(weighting[i].region.get().regionLiquids.oceanLiquidLevel, OCEAN_LEVELS[i]);
            EXPECT_FLOAT_EQ(weighting[i].weight, (i < 4 ? 0.5f : OUTER) * SCALE);
        }
        EXPECT_EQ(std::addressof(weighting[0].region.get()),
                  std::addressof(weighting[1].region.get()));
        EXPECT_EQ(std::addressof(weighting[0].region.get()),
                  std::addressof(weighting[4].region.get()));
        EXPECT_EQ(std::addressof(weighting[2].region.get()),
                  std::addressof(weighting[3].region.get()));
        EXPECT_EQ(std::addressof(weighting[2].region.get()),
                  std::addressof(weighting[5].region.get()));

        auto world = WorldTemplate::create(fixture.root(), size);
        ASSERT_TRUE(world) << world.error().what();
        (*world)->set_world_layout(*layout);
        auto block = (*world)->block_info(16, 8);
        ASSERT_TRUE(block) << block.error().what();
        EXPECT_TRUE(block->terrain);
        EXPECT_EQ(block->oceanLiquidLevel, 1);
    });

const GameTestRegistration SHARED_WEIGHTING_SAMPLES(
    "WorldTemplate", "SharedWeightingSamplesPreserveNoiseAndBiomes", [](GameTest& fixture) {
        auto& root = fixture.root();
        Vec2U const size(32, 16);
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        auto sand = (*materials)->material_id("sand");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(dirt && stone && sand && copper);

        Biome leftBiome;
        leftBiome.mainBlock = *dirt;
        Biome rightBiome;
        rightBiome.mainBlock = *stone;
        rightBiome.subBlocks.push_back(*sand);
        rightBiome.ores.push_back({*copper, 1.0f});
        auto leftStore = leftBiome.to_json();
        auto rightStore = rightBiome.to_json();
        ASSERT_TRUE(leftStore && rightStore);

        WorldRegion region;
        region.regionLiquids = {};
        region.terrainSelectorIndex = 1;
        region.blockBiomeIndex = region.environmentBiomeIndex = 1;
        auto left = region.to_json();
        region.blockBiomeIndex = region.environmentBiomeIndex = 2;
        region.subBlockSelectorIndexes.push_back(2);
        region.foregroundOreSelectorIndexes.push_back(3);
        region.backgroundOreSelectorIndexes.push_back(3);
        auto right = region.to_json();
        auto store =
            weighting_layout_store(size, 8, {weighting_layer(1, {left, right}, {16})},
                                   {*leftStore, *rightStore},
                                   {weighting_selector(size, "constant", {{"value", 1000}}),
                                    weighting_selector(size, "rotate",
                                                       {{"rotation", std::numbers::pi_v<float> / 2},
                                                        {"source",
                                                         JsonObject{{"type", "flatSurface"}}}},
                                                       2),
                                    weighting_selector(size, "flatSurface", {}, 7)});
        auto noise = [](float bias) -> Json {
            return JsonObject{{"type", "perlin"}, {"seed", 42}, {"amplitude", 0}, {"bias", bias}};
        };
        auto blockNoise = [&](Json horizontal, float vertical = 0) -> Json {
            return JsonObject{{"horizontalNoise", std::move(horizontal)},
                              {"verticalNoise", noise(vertical)},
                              {"xNoise", noise(0)},
                              {"yNoise", noise(0)}};
        };
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/world_template.config");
        ASSERT_TRUE(config) << config.error().what();
        auto threshold = config->get<float>("biomeTransitionThreshold", 0);
        ASSERT_TRUE(threshold) << threshold.error().what();
        auto world = WorldTemplate::create(root, size);
        ASSERT_TRUE(world) << world.error().what();

        struct Case {
            Json blockNoise;
            Json blendNoise;
            BiomeIndex blockBiome;
            MaterialId material;
            float transitionWeight;
        };
        for (auto const& sample : std::array{
                 Case{{}, {}, 1, *dirt, 1.0f},
                 Case{{},
                      noise(7),
                      1,
                      *dirt,
                      1.0f},  // No block noise: all three positions coincide.
                 // The ore selector remains positive at y=6 even when the block sample is at y=9.
                 Case{blockNoise(noise(7), 3), noise(0.75f), 2, *stone, 0.875f},
                 Case{blockNoise(noise(0)), noise(7), 2, *sand, 1.0f},
                 Case{blockNoise(noise(7)), noise(-7), 1, *dirt, 0.875f},
                 Case{blockNoise(noise(4)), noise(4), 2, *sand, 0.5f},
             }) {
            store["blockNoise"] = sample.blockNoise;
            store["blendNoise"] = sample.blendNoise;
            auto layout = WorldLayout::create(root, store);
            ASSERT_TRUE(layout) << layout.error().what();
            (*world)->set_world_layout(std::move(*layout));
            for (auto const& info :
                 {(*world)->block_info(12, 6), (*world)->block_biome_info(12, 6)}) {
                ASSERT_TRUE(info) << info.error().what();
                EXPECT_EQ(info->environmentBiomeIndex, 1);
                EXPECT_EQ(info->blockBiomeIndex, sample.blockBiome);
                EXPECT_EQ(info->foreground, sample.material);
                EXPECT_EQ(info->background, sample.material);
                EXPECT_EQ(info->biomeTransition, sample.transitionWeight < *threshold);
            }
            auto block = (*world)->block_info(12, 6);
            ASSERT_TRUE(block) << block.error().what();
            auto expectedOre = sample.blockBiome == 2 ? *copper : NO_MOD_ID;
            EXPECT_EQ(block->foregroundMod, expectedOre);
            EXPECT_EQ(block->backgroundMod, expectedOre);
        }

        Json invalid = JsonObject{{"type", "uninitialized"}, {"seed", 0}};
        for (bool invalidBlend : {true, false}) {
            store["blockNoise"] = invalidBlend ? Json{} : blockNoise(invalid);
            store["blendNoise"] = invalidBlend ? invalid : noise(0);
            auto layout = WorldLayout::create(root, store);
            ASSERT_TRUE(layout) << layout.error().what();
            (*world)->set_world_layout(std::move(*layout));
            // Do not skip invalid noise even when flat weighting below the first layer is empty.
            for (auto const& info :
                 {(*world)->block_info(12, 0), (*world)->block_biome_info(12, 0)}) {
                ASSERT_FALSE(info);
                EXPECT_TRUE(info.error().is<PerlinException>());
            }
        }
        store["layers"] = JsonArray{};
        store["blockNoise"] = Json{};
        store["blendNoise"] = invalid;
        auto emptyLayout = WorldLayout::create(root, store);
        ASSERT_TRUE(emptyLayout) << emptyLayout.error().what();
        (*world)->set_world_layout(std::move(*emptyLayout));
        for (auto const& info : {(*world)->block_info(12, 6), (*world)->block_biome_info(12, 6)}) {
            ASSERT_FALSE(info);
            EXPECT_TRUE(info.error().is<PerlinException>());
        }
    });

const GameTestRegistration BLOCK_SAMPLING_CONFIG_BRANCHES(
    "WorldTemplate", "SamplingConfigErrorsFollowOriginalBranches", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto patchPath = File::relative_to(overlay, "world_template.config.patch");
        // All selectors are stored inline. Load only the effective template
        // defaults, not the full terrain and biome catalogs for every branch.
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/world_template.config");
        ASSERT_TRUE(config) << config.error().what();
        auto defaults = config->repr();
        ASSERT_TRUE(defaults) << defaults.error().what();
        ASSERT_TRUE(write_test_assets(overlay, {{"preload.config", "[]"},
                                                {"world_template.config", *defaults}}));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();

        Vec2U const size{20, 16};
        WorldRegion region;
        region.regionLiquids = {};
        region.terrainSelectorIndex = 1;
        auto air = region.to_json();
        region.regionLiquids.encloseLiquids = true;
        region.regionLiquids.oceanLiquidLevel = 4;
        auto lake = region.to_json();
        region.regionLiquids = {};
        region.terrainSelectorIndex = 2;
        auto weak = region.to_json();
        region.terrainSelectorIndex = 3;
        auto equal = region.to_json();
        region.foregroundCaveSelectorIndex = 4;
        auto brokenCave = region.to_json();
        auto layoutStore =
            weighting_layout_store(size, 0,
                                   {weighting_layer(2, {air, lake, weak, equal, brokenCave},
                                                    {4, 8, 12, 16})},
                                   {},
                                   {weighting_selector(size, "constant", {{"value", -1}}),
                                    weighting_selector(size, "constant", {{"value", 1}}),
                                    weighting_selector(size, "constant", {{"value", 2}}),
                                    weighting_selector(size, "perlin",
                                                       {{"function", "uninitialized"},
                                                        {"octaves", 1},
                                                        {"freq", 1},
                                                        {"amp", 1}})});

        constexpr std::array FIELDS{"/biomeTransitionThreshold", "/surfaceCaveAttenuationDist",
                                    "/surfaceCaveAttenuationFactor"};
        constexpr std::array VALID_VALUES{0, 2, 1};
        for (std::size_t invalid = 0; invalid < FIELDS.size(); ++invalid) {
            SCOPED_TRACE(FIELDS[invalid]);
            JsonArray operations;
            for (std::size_t field = 0; field < FIELDS.size(); ++field) {
                operations.push_back(
                    JsonObject{{"op", "add"},
                               {"path", String(std::string_view(FIELDS[field]))},
                               {"value",
                                field == invalid ? Json(false) : Json(VALID_VALUES[field])}});
            }
            auto encoded = Json(std::move(operations)).repr();
            ASSERT_TRUE(encoded) << encoded.error().what();
            ASSERT_TRUE(File::write_file(*encoded, patchPath));
            if (invalid != 0)
                ASSERT_TRUE((*root)->hot_reload());
            auto world = WorldTemplate::create(**root, size);
            ASSERT_TRUE(world) << world.error().what();

            auto const defaultInfo = WorldTemplate::BlockInfo{}.to_json();
            for (auto const& info :
                 {(*world)->block_info(1, 3), (*world)->block_biome_info(1, 3)}) {
                ASSERT_TRUE(info) << info.error().what();
                EXPECT_EQ(info->to_json(), defaultInfo);
            }
            auto layout = WorldLayout::create(**root, layoutStore);
            ASSERT_TRUE(layout) << layout.error().what();
            (*world)->set_world_layout(std::move(*layout));
            for (auto const& info :
                 {(*world)->block_info(1, 0), (*world)->block_biome_info(1, 0)}) {
                ASSERT_TRUE(info) << info.error().what();
                EXPECT_EQ(info->to_json(), defaultInfo);
            }

            auto airInfo = (*world)->block_info(1, 3);
            auto lakeInfo = (*world)->block_info(5, 3);
            auto weakInfo = (*world)->block_info(9, 3);
            auto equalInfo = (*world)->block_info(13, 3);
            auto brokenInfo = (*world)->block_info(17, 3);
            auto biomeInfo = (*world)->block_biome_info(9, 3);
            if (invalid == 0) {
                for (auto const& info :
                     {airInfo, lakeInfo, weakInfo, equalInfo, brokenInfo, biomeInfo}) {
                    ASSERT_FALSE(info);
                    EXPECT_TRUE(info.error().is<JsonException>());
                }
            } else {
                ASSERT_TRUE(airInfo) << airInfo.error().what();
                EXPECT_FALSE(airInfo->terrain);
                ASSERT_TRUE(lakeInfo) << lakeInfo.error().what();
                EXPECT_TRUE(lakeInfo->terrain);
                EXPECT_TRUE(lakeInfo->foregroundCave);
                ASSERT_TRUE(biomeInfo) << biomeInfo.error().what();
                ASSERT_FALSE(weakInfo);
                EXPECT_TRUE(weakInfo.error().is<JsonException>());
                if (invalid == 1) {
                    ASSERT_FALSE(equalInfo);
                    EXPECT_TRUE(equalInfo.error().is<JsonException>());
                } else {
                    ASSERT_TRUE(equalInfo) << equalInfo.error().what();
                    EXPECT_TRUE(equalInfo->terrain);
                }
                ASSERT_FALSE(brokenInfo);
                EXPECT_TRUE(brokenInfo.error().is<PerlinException>());
            }

            (*world)->set_world_layout({});
            auto noLayout = (*world)->block_info(9, 3);
            ASSERT_TRUE(noLayout) << noLayout.error().what();
            EXPECT_EQ(noLayout->to_json(), defaultInfo);
        }
    });

const GameTestRegistration BLOCK_SELECTOR_BRANCHES(
    "WorldTemplate", "SelectorsStopAtFirstPositiveAndRespectCaves", [](GameTest& fixture) {
        auto& root = fixture.root();
        Vec2U const size{20, 16};
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto sand = (*materials)->material_id("sand");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(dirt && sand && copper);
        Biome biome;
        biome.mainBlock = *dirt;
        biome.subBlocks = {*dirt, *sand};
        biome.ores = {{*copper, 1.0f}, {NO_MOD_ID, 1.0f}};
        auto storedBiome = biome.to_json();
        ASSERT_TRUE(storedBiome) << storedBiome.error().what();

        WorldRegion region;
        region.regionLiquids = {};
        region.terrainSelectorIndex = 1;
        region.blockBiomeIndex = 1;
        region.subBlockSelectorIndexes = {2, 1};
        region.foregroundOreSelectorIndexes = {1};
        region.backgroundOreSelectorIndexes = {1, 0};
        auto solid = region.to_json();
        region.foregroundCaveSelectorIndex = 1;
        region.foregroundOreSelectorIndexes = {0};
        auto foregroundCave = region.to_json();
        region.backgroundCaveSelectorIndex = 1;
        region.backgroundOreSelectorIndexes = {0};
        auto bothCaves = region.to_json();
        region.subBlockSelectorIndexes = {0};
        auto brokenCaveMaterial = region.to_json();
        region.subBlockSelectorIndexes = {2};
        auto missingSubBlockSelector = region.to_json();

        auto layout =
            WorldLayout::create(root,
                                weighting_layout_store(size, 0,
                                                       {weighting_layer(0,
                                                                        {solid, foregroundCave,
                                                                         bothCaves,
                                                                         brokenCaveMaterial,
                                                                         missingSubBlockSelector},
                                                                        {4, 8, 12, 16})},
                                                       {*storedBiome},
                                                       {weighting_selector(size, "constant",
                                                                           {{"value", 1000}}),
                                                        weighting_selector(size, "constant",
                                                                           {{"value", 0}})}));
        ASSERT_TRUE(layout) << layout.error().what();
        auto world = WorldTemplate::create(root, size);
        ASSERT_TRUE(world) << world.error().what();
        (*world)->set_world_layout(std::move(*layout));

        auto solidBlock = (*world)->block_info(1, 6);
        ASSERT_TRUE(solidBlock) << solidBlock.error().what();
        EXPECT_EQ(solidBlock->foreground, *sand);
        EXPECT_EQ(solidBlock->background, *sand);
        EXPECT_EQ(solidBlock->foregroundMod, *copper);
        EXPECT_EQ(solidBlock->backgroundMod, *copper);
        auto caveBlock = (*world)->block_info(5, 6);
        ASSERT_TRUE(caveBlock) << caveBlock.error().what();
        EXPECT_TRUE(caveBlock->foregroundCave);
        EXPECT_FALSE(caveBlock->backgroundCave);
        EXPECT_EQ(caveBlock->foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(caveBlock->foregroundMod, NO_MOD_ID);
        EXPECT_EQ(caveBlock->background, *sand);
        EXPECT_EQ(caveBlock->backgroundMod, *copper);
        auto both = (*world)->block_info(9, 6);
        ASSERT_TRUE(both) << both.error().what();
        EXPECT_TRUE(both->foregroundCave);
        EXPECT_TRUE(both->backgroundCave);
        EXPECT_EQ(both->background, EMPTY_MATERIAL_ID);
        EXPECT_EQ(both->backgroundMod, NO_MOD_ID);
        for (auto const& info : {(*world)->block_info(13, 6), (*world)->block_biome_info(13, 6)}) {
            ASSERT_FALSE(info);
            EXPECT_TRUE(info.error().what().contains("TerrainSelectorIndex"));
        }
        for (auto const& info : {(*world)->block_info(17, 6), (*world)->block_biome_info(17, 6)}) {
            ASSERT_FALSE(info);
            EXPECT_TRUE(info.error().is<OutOfRangeException>());
        }
    });

JsonObject rolling_surface() {
    return {{"type", "displacement"},
            {"xType", "perlin"},
            {"xOctaves", 1},
            {"xFreq", 0.004},
            {"xAmp", 0},
            {"yType", "perlin"},
            {"yOctaves", 1},
            {"yFreq", 0.006},
            {"yAmp", 12},
            {"yYInfluence", 0.25},
            {"source", JsonObject{{"type", "flatSurface"}, {"adjustment", 0.5}}}};
}

const GameTestRegistration CUSTOM_TERRAIN_SAVE(
    "WorldTemplate", "LegacyOptionalFieldsPreserveCustomTerrainOrder", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto world = WorldTemplate::create(root, Vec2U{128, 128});
        ASSERT_TRUE(world) << world.error().what();
        (*world)->add_custom_terrain_region(PolyF(RectF(20, 30, 40, 50)));
        (*world)->add_custom_space_region(PolyF(RectF(24, 34, 36, 46)));
        auto saved = (*world)->store();
        ASSERT_TRUE(saved) << saved.error().what();
        auto legacy = *saved;
        String const optionalKeys[]{"celestialParameters", "worldParameters", "regionData"};
        for (auto const& key : optionalKeys) {
            auto omitted = legacy.erase(key);
            ASSERT_TRUE(omitted);
            legacy = std::move(*omitted);
        }
        auto loaded = WorldTemplate::create(root, legacy);
        ASSERT_TRUE(loaded) << loaded.error().what();
        auto stored = (*loaded)->store();
        ASSERT_TRUE(stored) << stored.error().what();
        auto regions = stored->get<JsonArray>("customTerrainRegions");
        ASSERT_TRUE(regions);
        ASSERT_EQ(regions->size(), 2u);
        EXPECT_EQ((*regions)[0].get<bool>("solid"), true);
        EXPECT_EQ((*regions)[1].get<bool>("solid"), false);
        EXPECT_EQ(saved->get("customTerrainRegions"), Json(std::move(*regions)));
        for (auto const& key : optionalKeys)
            EXPECT_EQ(stored->get(key), Json());
    });

const GameTestRegistration ADAPTIVE_TERRAIN_SAMPLING(
    "WorldTemplate", "AdaptiveTerrainPreservesSamplingVersionAndSurface", [](GameTest& fixture) {
        auto& root = fixture.root();
        // Neither extent ends on a density cell or sector boundary.
        constexpr int WIDTH = 131, HEIGHT = 99;
        constexpr auto AREA = WIDTH * HEIGHT;
        Vec2U const size{WIDTH, HEIGHT};
        WorldRegion region;
        region.terrainSelectorIndex = 1;
        auto layout = WorldLayout::create(
            root, weighting_layout_store(size, 0, {weighting_layer(0, {region.to_json()})}, {},
                                         {weighting_selector(size, "displacement",
                                                             rolling_surface(), 51)}));
        ASSERT_TRUE(layout) << layout.error().what();
        auto field = (*layout)->get_terrain_selector(1);
        ASSERT_TRUE(field) << field.error().what();
        auto fresh = WorldTemplate::create(root, size);
        ASSERT_TRUE(fresh) << fresh.error().what();
        (*fresh)->set_world_layout(*layout);
        auto saved = (*fresh)->store();
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(saved->get<int>("terrainSamplingVersion"), 2);
        for (auto version : {Json(), Json(3), Json(-1), Json(0.5)}) {
            auto unsupported = saved->set("terrainSamplingVersion", version);
            ASSERT_TRUE(unsupported);
            EXPECT_FALSE(WorldTemplate::create(root, *unsupported));
        }

        auto missing = saved->erase("terrainSamplingVersion");
        ASSERT_TRUE(missing);
        auto legacy = WorldTemplate::create(root, *missing);
        ASSERT_TRUE(legacy) << legacy.error().what();
        auto resaved = (*legacy)->store();
        ASSERT_TRUE(resaved) << resaved.error().what();
        ASSERT_EQ(resaved->get<int>("terrainSamplingVersion"), 0);
        auto oldReload = WorldTemplate::create(root, *resaved);
        ASSERT_TRUE(oldReload) << oldReload.error().what();
        auto reload = WorldTemplate::create(root, *saved);
        ASSERT_TRUE(reload) << reload.error().what();

        std::array<bool, AREA> cold;
        int changes = 0;
        for (int x = 0; x < WIDTH; ++x) {
            bool reachedAir = false;
            for (int y = 0; y < HEIGHT; ++y) {
                auto raw = field->get()->get(x, y);
                auto old = (*legacy)->block_info(x, y);
                auto block = (*fresh)->block_info(x, y);
                ASSERT_TRUE(raw && old && block) << x << "," << y;
                ASSERT_EQ(old->terrain, *raw > 0) << x << "," << y;
                cold[x * HEIGHT + y] = block->terrain;
                // A continuous displacement need not round like the legacy integer transform.
                // It must still produce one surface, with changes confined to its vicinity.
                if (block->terrain != old->terrain) {
                    ASSERT_LE(std::abs(*raw), 2.0f) << x << "," << y;
                    ++changes;
                }
                ASSERT_FALSE(reachedAir && block->terrain) << x << "," << y;
                reachedAir |= !block->terrain;
            }
        }
        EXPECT_LE(changes, 2 * WIDTH);

        (*reload)->enable_sampling_profile();
        (*oldReload)->enable_sampling_profile();
        {
            auto batch = (*reload)->block_batch({WIDTH - 1, HEIGHT - 1});
            ASSERT_TRUE(batch) << batch.error().what();
            WorldTemplate::BlockSampler reader(*batch);
            WorldTemplate::BlockSampler oldReader(**oldReload);
            for (int x = WIDTH - 1; x >= 0; --x) {
                for (int y = HEIGHT - 1; y >= 0; --y) {
                    auto block = reader.block_info(x, y);
                    auto old = oldReader.block_info(x, y);
                    auto raw = field->get()->get(x, y);
                    ASSERT_TRUE(block && old && raw) << x << "," << y;
                    ASSERT_EQ(block->terrain, cold[x * HEIGHT + y]) << x << "," << y;
                    ASSERT_EQ(old->terrain, *raw > 0) << x << "," << y;
                }
            }
        }
        auto stats = (*reload)->take_sampling_stats();
        EXPECT_EQ(stats.requests, AREA);
        EXPECT_EQ(stats.hits, 0u);
        EXPECT_EQ(stats.density8 + stats.density4 + stats.density2 + stats.density1, AREA);
        EXPECT_GT(stats.density8, 0u);
        EXPECT_GT(stats.density4 + stats.density2 + stats.density1, 0u);
        EXPECT_GT(stats.airTiles, 0u);
        EXPECT_GT(stats.rockTiles, 0u);
        EXPECT_GT(stats.densityNodes, 0u);
        EXPECT_LT(stats.densityNodes, AREA / 2);
        EXPECT_EQ((*oldReload)->take_sampling_stats().densityNodes, 0u);

        // Concurrent partitions cut through the lattice. A worker must not
        // inherit a different subdivision from the first reader of a page.
        auto parallel = WorldTemplate::create(root, *saved);
        ASSERT_TRUE(parallel) << parallel.error().what();
        ExecutionRuntime runtime("adaptive terrain", 4);
        SimulationBatches batches(runtime);
        auto sampled = batches.run(AREA, 128, [&](std::size_t first, std::size_t last,
                                                   std::size_t) -> std::expected<void, StarException> {
            WorldTemplate::BlockSampler worker(**parallel);
            for (auto i = first; i < last; ++i) {
                int x = int(i % WIDTH), y = int(i / WIDTH);
                auto info = worker.block_info(x, y);
                if (!info)
                    return std::unexpected(std::move(info.error()));
                if (info->terrain != cold[x * HEIGHT + y])
                    return std::unexpected(StarException::format("Terrain mismatch at {},{}", x, y));
            }
            return {};
        });
        ASSERT_TRUE(sampled) << sampled.error().what();
    });

const GameTestRegistration ADAPTIVE_TERRAIN_DETAILS(
    "WorldTemplate", "AdaptiveTerrainBlendsWrappedBiomesButKeepsCavesAndOreExact",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(dirt && stone && copper);
        Biome biome;
        biome.mainBlock = *dirt;
        biome.ores = {{*copper, 1.0f}};
        auto soil = biome.to_json();
        biome.mainBlock = *stone;
        auto rock = biome.to_json();
        ASSERT_TRUE(soil && rock);

        constexpr int WIDTH = 69;
        Vec2U const size{WIDTH, 91};
        WorldRegion region;
        region.blockBiomeIndex = region.environmentBiomeIndex = 1;
        region.terrainSelectorIndex = 1;
        region.foregroundCaveSelectorIndex = 3;
        region.foregroundOreSelectorIndexes = region.backgroundOreSelectorIndexes = {4};
        auto left = region.to_json();
        region.blockBiomeIndex = region.environmentBiomeIndex = 2;
        region.terrainSelectorIndex = 2;
        auto right = region.to_json();
        auto rough = rolling_surface();
        rough["yFreq"] = 0.21;
        rough["yAmp"] = 6;
        rough["yYInfluence"] = 0;
        rough["source"] = rolling_surface();
        // Reuse a smooth graph as a cave selector. Its integer transform must still be
        // evaluated at each weighted image, whereas ore uses the canonical world x.
        auto cave = rolling_surface();
        cave["yAmp"] = 5;
        auto store = weighting_layout_store(
            size, 12, {weighting_layer(0, {left, right}, {33})}, {*soil, *rock},
            {weighting_selector(size, "displacement", std::move(rough), 53),
             weighting_selector(size, "displacement", rolling_surface(), 70),
             weighting_selector(size, "displacement", std::move(cave), 10),
             weighting_selector(size, "perlin", {{"function", "perlin"}, {"octaves", 1},
                                                  {"freq", 0.31}, {"amp", 1}})});
        auto layout = WorldLayout::create(root, store);
        ASSERT_TRUE(layout) << layout.error().what();
        auto world = WorldTemplate::create(root, size);
        ASSERT_TRUE(world) << world.error().what();
        (*world)->set_world_layout(*layout);
        auto caves = (*layout)->get_terrain_selector(3);
        auto ores = (*layout)->get_terrain_selector(4);
        ASSERT_TRUE(caves && ores);
        auto batch = (*world)->block_batch({-1, 0});
        ASSERT_TRUE(batch) << batch.error().what();
        WorldTemplate::BlockSampler reader(*batch);
        int tunnels = 0, veins = 0, bare = 0;
        for (int x = WIDTH - 1; x >= 0; --x) {
            for (int y = 90; y >= 0; --y) {
                auto weights = (*layout)->get_weighting(x, y);
                ASSERT_FALSE(weights.empty());
                float density = 0, hollow = 0;
                for (auto const& weight : weights) {
                    auto index = weight.region.get().terrainSelectorIndex;
                    auto field = (*layout)->get_terrain_selector(index);
                    ASSERT_TRUE(field) << field.error().what();
                    auto raw = field->get()->get(weight.xValue, y);
                    ASSERT_TRUE(raw) << raw.error().what();
                    density += *raw * weight.weight;
                    if (y < 20) {
                        auto value = caves->get()->get(weight.xValue, y);
                        ASSERT_TRUE(value) << value.error().what();
                        hollow += *value * weight.weight;
                    }
                }
                // First touch through both wrapped images, not a warm canonical cache hit.
                auto block = reader.block_info(x < 33 ? x + WIDTH : x - WIDTH, y);
                ASSERT_TRUE(block) << block.error().what();
                auto primary = weights[0].region.get().blockBiomeIndex;
                ASSERT_EQ(block->blockBiomeIndex, primary) << x << "," << y;
                ASSERT_EQ(block->environmentBiomeIndex, primary) << x << "," << y;
                if (block->terrain != (density > 0))
                    ASSERT_LE(std::abs(density), 2.0f) << x << "," << y;
                if (y >= 20)
                    continue;

                // This band is well below surface attenuation, even in the lower biome.
                auto ore = ores->get()->get(x, y);
                ASSERT_TRUE(ore) << ore.error().what();
                auto mod = *ore > 0 ? *copper : NO_MOD_ID;
                auto material = primary == 1 ? *dirt : *stone;
                ASSERT_TRUE(block->terrain);
                ASSERT_EQ(block->foregroundCave, hollow > 0) << x << "," << y;
                ASSERT_FALSE(block->backgroundCave);
                ASSERT_EQ(block->foreground, hollow > 0 ? EMPTY_MATERIAL_ID : material);
                ASSERT_EQ(block->background, material);
                ASSERT_EQ(block->foregroundMod, hollow > 0 ? NO_MOD_ID : mod);
                ASSERT_EQ(block->backgroundMod, mod);
                if (hollow > 0)
                    ++tunnels;
                else if (*ore > 0)
                    ++veins;
                else
                    ++bare;
            }
        }
        EXPECT_GT(tunnels, 0);
        EXPECT_GT(veins, 0);
        EXPECT_GT(bare, 0);
    });

const GameTestRegistration ADAPTIVE_TERRAIN_DISCRETE(
    "WorldTemplate", "AdaptiveTerrainRetainsSingleTileGapsInDiscreteGraphs", [](GameTest& fixture) {
        Vec2U const size{67, 32};
        WorldRegion region;
        region.terrainSelectorIndex = 1;
        // Only y=13 can be open. A coarse lattice would miss the perforated row entirely.
        JsonArray sources{JsonObject{{"type", "flatSurface"}},
                          JsonObject{{"type", "flatSurface"}, {"flip", true}},
                          JsonObject{{"type", "perlin"}, {"function", "perlin"}, {"octaves", 1},
                                     {"freq", 0.37}, {"amp", 1}}};
        auto graph = weighting_selector(size, "minmax", {{"sources", std::move(sources)}}, 13);
        auto layout = WorldLayout::create(
            fixture.root(), weighting_layout_store(size, 0, {weighting_layer(0, {region.to_json()})},
                                                    {}, {std::move(graph)}));
        ASSERT_TRUE(layout) << layout.error().what();
        auto field = (*layout)->get_terrain_selector(1);
        ASSERT_TRUE(field) << field.error().what();
        auto world = WorldTemplate::create(fixture.root(), size);
        ASSERT_TRUE(world) << world.error().what();
        (*world)->set_world_layout(*layout);
        WorldTemplate::BlockSampler reader(**world);
        int gaps = 0;
        for (int x = 0; x < 67; ++x) {
            for (int y = 8; y <= 16; ++y) {
                auto raw = field->get()->get(x, y);
                auto block = reader.block_info(x, y);
                ASSERT_TRUE(raw && block);
                ASSERT_EQ(block->terrain, *raw > 0) << x << "," << y;
                if (!block->terrain) {
                    ASSERT_EQ(y, 13);
                    ++gaps;
                }
            }
        }
        EXPECT_GT(gaps, 0);
        EXPECT_LT(gaps, 67);
    });

const GameTestRegistration ADAPTIVE_CAVE_LAYERS(
    "WorldTemplate", "CaveContoursShareOnlyIdenticalLayersAndSurviveReload", [](GameTest& fixture) {
        auto& root = fixture.root();
        Vec2U const size{93, 75};
        WorldRegion region;
        region.terrainSelectorIndex = 1;
        region.foregroundCaveSelectorIndex = region.backgroundCaveSelectorIndex = 2;
        JsonObject noise{{"function", "perlin"}, {"octaves", 2}, {"freq", 0.0125}, {"amp", 40}};
        auto solid = weighting_selector(size, "constant", {{"value", 1000}});
        auto field = weighting_selector(size, "perlin", noise);
        auto seeded = field.set("parameters", JsonObject{{"worldWidth", size[0]},
                                                         {"baseHeight", 0},
                                                         {"seed", 1234},
                                                         {"commonality", 1}});
        ASSERT_TRUE(seeded);
        auto makeLayout = [&] {
            return WorldLayout::create(
                root, weighting_layout_store(size, 0, {weighting_layer(0, {region.to_json()})},
                                             {}, {solid, field, *seeded}));
        };
        auto layout = makeLayout();
        ASSERT_TRUE(layout) << layout.error().what();
        auto world = WorldTemplate::create(root, size);
        ASSERT_TRUE(world);
        (*world)->set_world_layout(*layout);
        auto saved = (*world)->store();
        ASSERT_TRUE(saved);
        auto original = saved->set("terrainSamplingVersion", 1);
        ASSERT_TRUE(original);
        auto legacy = WorldTemplate::create(root, *original);
        auto current = WorldTemplate::create(root, *saved);
        ASSERT_TRUE(legacy && current);
        auto roundTrip = (*legacy)->store();
        ASSERT_TRUE(roundTrip);
        EXPECT_EQ(roundTrip->get<int>("terrainSamplingVersion"), 1);
        (*current)->enable_sampling_profile();
        (*legacy)->enable_sampling_profile();
        auto raw = (*layout)->get_terrain_selector(2);
        ASSERT_TRUE(raw);
        unsigned openings = 0, rock = 0;
        {
            WorldTemplate::BlockSampler reader(**current);
            WorldTemplate::BlockSampler old(**legacy);
            for (int x = 92; x >= 0; --x) {
                for (int y = 74; y >= 0; --y) {
                    auto density = raw->get()->get(x, y);
                    auto block = reader.block_info(x - 93, y);
                    auto prior = old.block_info(x, y);
                    ASSERT_TRUE(density && block && prior);
                    ASSERT_EQ(block->foregroundCave, *density > 0) << x << "," << y;
                    ASSERT_EQ(block->backgroundCave, block->foregroundCave);
                    ASSERT_EQ(block->foregroundCave, prior->foregroundCave);
                    if (*density > 0)
                        ++openings;
                    else
                        ++rock;
                }
            }
        }
        EXPECT_GT(openings, 0u);
        EXPECT_GT(rock, 0u);
        auto stats = (*current)->take_sampling_stats().cave;
        EXPECT_EQ(stats.shared, openings + rock);
        EXPECT_EQ(stats.coarse + stats.refined + stats.exact, stats.shared);
        EXPECT_GT(stats.coarse, 0u);
        EXPECT_GT(stats.refined, 0u);
        EXPECT_GT(stats.exact, 0u);
        EXPECT_LT(stats.noise, stats.shared);
        auto exact = (*legacy)->take_sampling_stats().cave;
        EXPECT_EQ(exact.nodes, 0u);
        EXPECT_GT(exact.batches, 0u);
        EXPECT_EQ(exact.exact, openings + rock);

        // A one-cell stratum can contribute both images to a wrapped blend.
        // Sampling complete columns must not recompute four lanes per tile.
        TerrainSelector::CaveStats seam;
        TerrainSelector::CaveContext context;
        context.batch = true;
        context.stats = seam;
        context.begin_column(1);
        for (int y = -4; y < 4; ++y) {
            for (int x : {1, -92, 94}) {
                auto expected = raw->get()->get(x, y);
                auto actual = raw->get()->get_cave(x, y, context);
                ASSERT_TRUE(expected && actual);
                EXPECT_EQ(*actual, *expected);
            }
        }
        EXPECT_LE(seam.noise, seam.exact);

        // Reuse the reader across a layout revision with two independent seeds.
        WorldTemplate::BlockSampler reader(**world);
        ASSERT_TRUE(reader.block_info(0, 0));
        region.backgroundCaveSelectorIndex = 3;
        auto changed = makeLayout();
        ASSERT_TRUE(changed);
        (*world)->set_world_layout(*changed);
        auto background = (*changed)->get_terrain_selector(3);
        ASSERT_TRUE(background);
        bool distinct = false;
        for (int x = 0; x < 93; ++x) {
            auto block = reader.block_info(x, 1);
            auto value = background->get()->get(x, 1);
            ASSERT_TRUE(value && block);
            ASSERT_EQ(block->backgroundCave, *value > 0);
            distinct |= block->foregroundCave != block->backgroundCave;
        }
        EXPECT_TRUE(distinct);
    });

const GameTestRegistration INVALID_CAVE_GRID(
    "WorldTemplate", "CaveGridRejectsInvalidStridesBeforeSampling", [](GameTest& fixture) {
        Vec2U const size{32, 32};
        for (auto selector : {weighting_selector(size, "wormcave", {{"sectorSize", 0}}),
                              weighting_selector(size, "karstcave", {{"sectorSize", 0}}),
                              weighting_selector(size, "karstcave", {{"layerResolution", 0}})}) {
            auto layout = WorldLayout::create(
                fixture.root(), weighting_layout_store(size, 0, {}, {}, {selector}));
            ASSERT_FALSE(layout);
            EXPECT_TRUE(layout.error().is<TerrainException>());
        }
    });

const GameTestRegistration CAVE_COORDINATE_LIMITS(
    "WorldTemplate", "CaveCoordinatesRejectOverflowBeforeBuildingOrTruncating",
    [](GameTest& fixture) {
        Vec2U const size{32, 32};
        auto worms = weighting_selector(size, "wormcave",
                                        {{"sectorSize", 3},
                                         {"sectorRadius", 1},
                                         {"numberOfWormsPerSectorRange", JsonArray{0.0f, 0.0f}},
                                         {"wormSizeRange", JsonArray{1.0f, 2.0f}},
                                         {"wormLengthRange", JsonArray{1.0f, 2.0f}},
                                         {"wormTaperDistance", 0.5f},
                                         {"wormAngleRange", JsonArray{0.0f, 1.0f}},
                                         {"wormTurnChance", 0.1f},
                                         {"wormTurnRate", 0.2f}});
        auto displacement = weighting_selector(size, "displacement", rolling_surface());
        auto layout =
            WorldLayout::create(fixture.root(),
                                weighting_layout_store(size, 0, {}, {}, {worms, displacement}));
        ASSERT_TRUE(layout) << layout.error().what();
        auto cave = (*layout)->get_terrain_selector(1);
        auto warp = (*layout)->get_terrain_selector(2);
        ASSERT_TRUE(cave && warp);
        constexpr int LOW = std::numeric_limits<int>::min();
        constexpr int HIGH = std::numeric_limits<int>::max();
        // LOW rounds down past INT_MIN; LOW+2 is aligned but its neighbor is not representable.
        for (int x : {LOW, LOW + 2, HIGH}) {
            auto value = cave->get()->get(x, 0);
            ASSERT_FALSE(value);
            EXPECT_TRUE(value.error().is<TerrainException>());
        }
        auto inside = cave->get()->get(LOW + 5, 0);
        ASSERT_TRUE(inside) << inside.error().what();
        EXPECT_EQ(*inside, -1.0f);

        // The zero-amplitude x warp still rounds HIGH to 2^31 in single precision.
        TerrainSelector::CaveContext context;
        context.batch = true;
        auto scalar = warp->get()->get(HIGH, 0);
        auto batch = warp->get()->get_cave(HIGH, 0, context);
        ASSERT_FALSE(scalar);
        ASSERT_FALSE(batch);
        EXPECT_TRUE(scalar.error().is<TerrainException>());
        EXPECT_TRUE(batch.error().is<TerrainException>());
    });

const GameTestRegistration PARALLEL_CACHED_TERRAIN_SAMPLING(
    "WorldTemplate", "ParallelCachedSamplingMatchesSerial", [](GameTest& fixture) {
        auto& root = fixture.root();
        Vec2U const size{64, 40};
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        Biome biome;
        biome.mainBlock = *dirt;
        auto biomeJson = biome.to_json();
        ASSERT_TRUE(biomeJson) << biomeJson.error().what();

        auto perlin = [](String const& function) {
            return JsonObject{{"type", function},   {"octaves", 1}, {"frequency", 0.125f},
                              {"amplitude", 12.0f}, {"bias", 0.0f}, {"alpha", 2.0f},
                              {"beta", 2.0f}};
        };
        auto parameters = [&]() {
            return JsonObject{{"worldWidth", size[0]},
                              {"baseHeight", 20},
                              {"seed", 42},
                              {"commonality", 1.0f}};
        };
        auto selector = [&](String type, JsonObject config) {
            return JsonObject{{"type", std::move(type)},
                              {"config", std::move(config)},
                              {"parameters", parameters()}};
        };
        JsonArray selectors;
        selectors.push_back(selector("cache", JsonObject{{"lruCacheSize", 4},
                                                         {"source", JsonObject{{"type", "constant"},
                                                                               {"value", 1.0f}}}}));
        selectors.push_back(
            selector("islandSurface", JsonObject{{"islandElevation", 24.0f},
                                                 {"islandTaperPoint", 0.2f},
                                                 {"islandHeight", perlin("perlin")},
                                                 {"islandDepth", perlin("billow")},
                                                 {"islandDecision", perlin("ridgedMulti")}}));
        selectors.push_back(
            selector("karstcave", JsonObject{{"sectorSize", 7},
                                             {"layerResolution", 1},
                                             {"layerDensity", 1.0f},
                                             {"bufferHeight", 1},
                                             {"caveTaperPoint", 1.0f},
                                             {"layerPerlinsCacheSize", 2},
                                             {"sectorCacheSize", 2},
                                             {"caveDecision", perlin("perlin")},
                                             {"layerHeightVariation", perlin("billow")},
                                             {"caveHeightVariation", perlin("perlin")},
                                             {"caveFloorVariation", perlin("ridgedMulti")}}));
        selectors.push_back(
            selector("wormcave", JsonObject{{"sectorSize", 8},
                                            {"lruCacheSize", 2},
                                            {"numberOfWormsPerSectorRange", JsonArray{0.25f, 0.5f}},
                                            {"wormSizeRange", JsonArray{0.5f, 1.0f}},
                                            {"wormLengthRange", JsonArray{1.0f, 2.0f}},
                                            {"wormTaperDistance", 0.5f},
                                            {"wormAngleRange", JsonArray{0.0f, 6.2831853f}},
                                            {"wormTurnChance", 0.1f},
                                            {"wormTurnRate", 0.2f},
                                            {"wormSpeed", 1.0f},
                                            {"sectorRadius", 0}}));

        JsonArray layers;
        for (int band = 0; band < 4; ++band) {
            WorldRegion region;
            region.regionLiquids = {};
            region.terrainSelectorIndex = static_cast<TerrainSelectorIndex>(band + 1);
            region.foregroundCaveSelectorIndex = 3;
            region.backgroundCaveSelectorIndex = 4;
            region.blockBiomeIndex = 1;
            region.environmentBiomeIndex = 1;
            layers.push_back(JsonObject{{"yStart", band * 10},
                                        {"boundaries", JsonArray{}},
                                        {"cells", JsonArray{region.to_json()}}});
        }
        auto layoutStore = weighting_layout_store(size, 1.0f, std::move(layers),
                                                  JsonArray{*biomeJson}, std::move(selectors));

        auto makeTemplate = [&]() -> std::expected<std::shared_ptr<WorldTemplate>, StarException> {
            auto layout = WorldLayout::create(root, layoutStore);
            if (!layout)
                return std::unexpected(std::move(layout.error()));
            auto world = WorldTemplate::create(root, size);
            if (!world)
                return std::unexpected(std::move(world.error()));
            (*world)->set_world_layout(std::move(*layout));
            return *world;
        };

        auto serialTemplate = makeTemplate();
        ASSERT_TRUE(serialTemplate) << serialTemplate.error().what();
        // Cross sector boundaries, including negative images, with a cache
        // smaller than the working set. A retained sector must survive eviction.
        auto catalog = (*serialTemplate)->world_layout();
        TerrainSelector::CaveContext context;
        context.batch = true;
        TerrainSelector::CaveStats counters;
        context.stats = counters;
        for (auto index : {2, 3, 4}) {
            auto selector = catalog->get_terrain_selector(index);
            ASSERT_TRUE(selector);
            for (int x : {-9, -8, -1, 0, 7, 8, 64, -9}) {
                for (int y = -10; y <= 18; ++y) {
                    auto value = selector->get()->get_cave(x, y, context);
                    auto expected = selector->get()->get(x, y);
                    ASSERT_TRUE(value && expected);
                    EXPECT_EQ(*value, *expected) << index << " at " << x << "," << y;
                }
            }
        }
        EXPECT_GT(counters.sectorHits, 0u);
        EXPECT_GT(counters.sectorBuilds, 0u);
        EXPECT_GT(counters.batches, 0u);
        List<WorldTemplate::BlockInfo> serial;
        serial.reserve(static_cast<std::size_t>(size[0]) * size[1]);
        for (int x = 0; x < static_cast<int>(size[0]); ++x) {
            for (int y = 0; y < static_cast<int>(size[1]); ++y) {
                auto info = (*serialTemplate)->block_info(x, y);
                ASSERT_TRUE(info) << x << "," << y << ": " << info.error().what();
                serial.push_back(*info);
            }
        }

        auto parallelTemplate = makeTemplate();
        ASSERT_TRUE(parallelTemplate) << parallelTemplate.error().what();
        std::size_t const count = static_cast<std::size_t>(size[0]) * size[1];
        constexpr std::size_t GRAIN = 128;
        auto const slots = SimulationBatches::partition_count(count, GRAIN);
        std::array<List<WorldTemplate::BlockInfo>, SimulationBatches::MAX_PARTITIONS> parallel;
        ExecutionRuntime runtime("terrain cache sampling", 4);
        SimulationBatches batches(runtime);
        auto ran = batches.run(count, GRAIN,
                               [&](std::size_t first, std::size_t last,
                                   std::size_t slot) -> std::expected<void, StarException> {
                                   auto& output = parallel[slot];
                                   output.reserve(last - first);
                                   for (std::size_t index = first; index < last; ++index) {
                                       int x = static_cast<int>(index / size[1]);
                                       int y = static_cast<int>(index % size[1]);
                                       auto info = (*parallelTemplate)->block_info(x, y);
                                       if (!info)
                                           return std::unexpected(std::move(info.error()));
                                       output.push_back(*info);
                                   }
                                   return {};
                               });
        ASSERT_TRUE(ran) << ran.error().what();
        std::size_t offset = 0;
        for (std::size_t slot = 0; slot < slots; ++slot) {
            for (auto const& value : parallel[slot]) {
                ASSERT_LT(offset, serial.size());
                EXPECT_EQ(value.to_json(), serial[offset].to_json()) << "sample " << offset;
                ++offset;
            }
        }
        EXPECT_EQ(offset, serial.size());

        auto batchTemplate = makeTemplate();
        ASSERT_TRUE(batchTemplate) << batchTemplate.error().what();
        WorldTemplate::BlockSampler reader(**batchTemplate);
        for (std::size_t i = 0; i < serial.size(); ++i) {
            auto block = reader.block_info(i / size[1], i % size[1]);
            ASSERT_TRUE(block) << block.error().what();
            EXPECT_EQ(block->to_json(), serial[i].to_json()) << "column sample " << i;
        }
    });

const GameTestRegistration PARTITION_SAMPLING_PARITY(
    "WorldTemplate", "PartitionSamplersMatchColdBlocksAndSites", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(dirt && stone && copper);
        Biome biome;
        biome.mainBlock = *dirt;
        auto soil = biome.to_json();
        biome.mainBlock = *stone;
        biome.ores = {{*copper, 1.0f}};
        auto rock = biome.to_json();
        ASSERT_TRUE(soil && rock);

        Vec2U const size{97, 70};
        WorldRegion region;
        region.blockBiomeIndex = region.environmentBiomeIndex = 1;
        region.regionLiquids.oceanLiquid = 1;
        region.regionLiquids.oceanLiquidLevel = 55;
        auto air = region.to_json();
        region.terrainSelectorIndex = 3;
        auto left = region.to_json();
        region.terrainSelectorIndex = 4;
        region.blockBiomeIndex = region.environmentBiomeIndex = 2;
        region.regionLiquids = {.caveLiquid = 1,
                                .caveLiquidSeedDensity = 0.375f,
                                .encloseLiquids = true,
                                .fillMicrodungeons = true};
        region.foregroundOreSelectorIndexes = {2};
        region.backgroundOreSelectorIndexes = {1};
        auto right = region.to_json();
        region.foregroundCaveSelectorIndex = 1;
        auto cave = region.to_json();
        region.backgroundCaveSelectorIndex = 1;
        auto tunnel = region.to_json();
        auto displaced = [&](float influence) {
            return weighting_selector(size, "displacement",
                                      {{"xType", "perlin"},
                                       {"xOctaves", 1},
                                       {"xFreq", 0.1},
                                       {"xAmp", 3},
                                       {"xAlpha", 2},
                                       {"xBeta", 2},
                                       {"xYInfluence", 1.0f - influence},
                                       {"yType", "billow"},
                                       {"yOctaves", 2},
                                       {"yFreq", 0.1},
                                       {"yAmp", 12},
                                       {"yAlpha", 2},
                                       {"yBeta", 2},
                                       {"yYInfluence", influence},
                                       {"yClamp", JsonArray{-7, 8}},
                                       {"yClampSmoothing", 2},
                                       {"source", JsonObject{{"type", "flatSurface"}}}},
                                      36);
        };
        auto store =
            weighting_layout_store(size, 6.5f,
                                   {weighting_layer(0, {left, right}, {32}),
                                    weighting_layer(24, {cave, tunnel}, {64}),
                                    weighting_layer(34, {right, left}, {33}),
                                    weighting_layer(48, {air})},
                                   {*soil, *rock},
                                   {weighting_selector(size, "constant", {{"value", 1000}}),
                                    weighting_selector(size, "flatSurface", {}, 18), displaced(0),
                                    displaced(1)});
        auto noise = [](int seed) {
            return JsonObject{{"type", "perlin"}, {"seed", seed},      {"frequency", 0.13f},
                              {"octaves", 2},     {"amplitude", 3.5f}, {"bias", -0.25f}};
        };
        store["blockNoise"] = JsonObject{{"horizontalNoise", noise(41)},
                                         {"verticalNoise", noise(42)},
                                         {"xNoise", noise(43)},
                                         {"yNoise", noise(44)}};
        store["blendNoise"] = noise(45);
        auto reference = WorldTemplate::create(root, size);
        auto world = WorldTemplate::create(root, size);
        ASSERT_TRUE(reference && world);
        auto layout = WorldLayout::create(root, store);
        auto independent = WorldLayout::create(root, store);
        ASSERT_TRUE(layout) << layout.error().what();
        ASSERT_TRUE(independent) << independent.error().what();
        (*reference)->set_world_layout(*layout);
        (*world)->set_world_layout(std::move(*independent));

        WorldLayout::SamplingWindow window;
        auto const& noiseField = (*layout)->block_noise();
        ASSERT_TRUE(noiseField);
        List<Vec2I> positions;
        for (int x : {-98, -1, 0, 1, 16, 31, 32, 33, 49, 63, 64, 65, 96, 97, 129}) {
            for (int y = -1; y <= 70; ++y) {
                Vec2I pos{x, y};
                SCOPED_TRACE(::testing::Message() << x << "," << y);
                auto expected = (*layout)->get_weighting(x, y);
                auto weights = window.get_weighting(**layout, x, y);
                ASSERT_EQ(weights.size(), expected.size());
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    EXPECT_EQ(weights[i].xValue, expected[i].xValue);
                    EXPECT_EQ(weights[i].weight, expected[i].weight);
                    EXPECT_EQ(std::addressof(weights[i].region.get()),
                              std::addressof(expected[i].region.get()));
                }
                auto displaced = noiseField->apply(pos, size);
                auto cached = window.apply(*noiseField, pos, size);
                ASSERT_TRUE(displaced && cached);
                EXPECT_EQ(*cached, *displaced);
                if (y >= 0)
                    positions.push_back(pos);
            }
        }

        struct Sample {
            WorldTemplate::BlockInfo block;
            WorldTemplate::BiomeItemSites sites;
        };
        std::vector<Sample> samples(positions.size());
        ExecutionRuntime runtime("partition sampling", 4);
        SimulationBatches batches(runtime);
        auto ran = batches.run(positions.size(), 64,
                               [&](std::size_t first, std::size_t last,
                                   std::size_t) -> std::expected<void, StarException> {
                                   WorldTemplate::BlockSampler reader(**world);
                                   for (auto i = first; i < last; ++i) {
                                       auto pos = positions[i];
                                       auto sites = reader.biome_item_sites_at(pos);
                                       if (!sites)
                                           return std::unexpected(std::move(sites.error()));
                                       auto block = reader.block_info(pos[0], pos[1]);
                                       if (!block)
                                           return std::unexpected(std::move(block.error()));
                                       samples[i] = {*block, *sites};
                                   }
                                   return {};
                               });
        ASSERT_TRUE(ran) << ran.error().what();
        for (std::size_t i = 0; i < positions.size(); ++i) {
            auto pos = positions[i];
            SCOPED_TRACE(::testing::Message() << pos[0] << "," << pos[1]);
            auto block = (*reference)->block_info(pos[0], pos[1]);
            auto sites = (*reference)->biome_item_sites_at(pos);
            ASSERT_TRUE(block) << block.error().what();
            ASSERT_TRUE(sites) << sites.error().what();
            EXPECT_EQ(samples[i].block.to_json(), block->to_json());
            EXPECT_EQ(samples[i].sites.surface, sites->surface);
            EXPECT_EQ(samples[i].sites.caveFloor, sites->caveFloor);
            EXPECT_EQ(samples[i].sites.caveCeiling, sites->caveCeiling);
            EXPECT_EQ(samples[i].sites.caveBackground, sites->caveBackground);
            EXPECT_EQ(samples[i].sites.ocean, sites->ocean);
        }
    });

const GameTestRegistration PARTITION_SAMPLING_INVALIDATION(
    "WorldTemplate", "PartitionSamplerTracksEditsAndPageRevisits", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(write_test_assets(overlay, {{"preload.config", "[]"},
                                                {"world_template.config",
                                                 R"({"blockCacheSize":1,"customTerrainBlendSize":2,
                                                     "customTerrainBlendWeight":100})"}}));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        Vec2U const size{513, 97};
        auto world = WorldTemplate::create(**root, size);
        ASSERT_TRUE(world) << world.error().what();
        WorldTemplate::BlockSampler reader(**world);
        WorldRegion region;
        region.regionLiquids.oceanLiquidLevel = 41;
        auto air = region.to_json();
        region.terrainSelectorIndex = 1;
        region.regionLiquids.oceanLiquidLevel = 57;
        auto rock = region.to_json();
        auto store = weighting_layout_store(size, 0, {weighting_layer(0, {air, rock}, {255})}, {},
                                            {weighting_selector(size, "constant", {{"value", 1}})});
        auto layout = WorldLayout::create(**root, store);
        ASSERT_TRUE(layout) << layout.error().what();
        (*world)->set_world_layout(std::move(*layout));

        auto check = [&](int x, int y, bool solid, int level) {
            auto block = reader.block_info(x, y);
            ASSERT_TRUE(block) << block.error().what();
            EXPECT_EQ(block->terrain, solid) << x << "," << y;
            EXPECT_EQ(block->oceanLiquidLevel, level) << x << "," << y;
        };
        auto checkSurface = [&](bool present) {
            auto sites = reader.biome_item_sites_at({32, 36});
            ASSERT_TRUE(sites) << sites.error().what();
            EXPECT_EQ(sites->surface.has_value(), present);
        };
        check(32, -1, false, 0);
        check(32, 32, false, 41);
        auto batch = (*world)->block_batch({32, 32});
        ASSERT_TRUE(batch) << batch.error().what();
        WorldTemplate::BlockSampler pinned(*batch);
        std::array<WorldTemplate::BlockInfo, 2> prefix;
        ASSERT_EQ(pinned.ready_column(32 + 513, 32, prefix), 1u);
        EXPECT_FALSE(prefix.front().terrain);
        EXPECT_EQ(prefix.front().oceanLiquidLevel, 41);
        checkSurface(false);
        (*world)->add_custom_terrain_region(PolyF(RectF(30, 30, 34, 34)));
        EXPECT_EQ(pinned.ready_column(32, 32, prefix), 0u);
        // The solid hint extends one tile above the polygon; the surface is at y=36.
        checkSurface(true);
        check(32 + 513, 32, true, 41);
        WorldTemplate::BlockSampler lateReader(*batch);
        auto edited = lateReader.block_info(32, 32);
        ASSERT_TRUE(edited) << edited.error().what();
        EXPECT_TRUE(edited->terrain);
        for (int x = 0; x <= 512; x += 32) {
            for (int y : {0, 31, 32, 64, 96}) {
                bool east = x >= 256;
                check(x, y, east || (x == 32 && (y == 31 || y == 32)), east ? 57 : 41);
            }
        }
        check(32, 32, true, 41);
        (*world)->clear_custom_terrains();
        checkSurface(false);
        check(32, 32, false, 41);
        store["layers"] = JsonArray{weighting_layer(0, {rock})};
        auto replacement = WorldLayout::create(**root, store);
        ASSERT_TRUE(replacement) << replacement.error().what();
        (*world)->set_world_layout(std::move(*replacement));
        check(32, 32, true, 57);
        (*world)->add_custom_space_region(PolyF(RectF(30, 30, 34, 34)));
        check(32, 32, false, 57);
        (*world)->clear_custom_terrains();
        check(32, 32, true, 57);
        store["blendNoise"] = JsonObject{{"type", "uninitialized"}, {"seed", 0}};
        auto broken = WorldLayout::create(**root, store);
        ASSERT_TRUE(broken) << broken.error().what();
        (*world)->set_world_layout(std::move(*broken));
        auto failedBlock = reader.block_info(32, 32);
        auto failedSites = reader.biome_item_sites_at({32, 32});
        ASSERT_FALSE(failedBlock);
        ASSERT_FALSE(failedSites);
        EXPECT_TRUE(failedBlock.error().is<PerlinException>());
        EXPECT_TRUE(failedSites.error().is<PerlinException>());
        (*world)->set_world_layout({});
        check(32, 32, false, 0);
        checkSurface(false);
    });

const GameTestRegistration GENERATION_SNAPSHOT_ISOLATION(
    "WorldTemplate", "GenerationSnapshotIsolatesLayoutAndTerrainEdits", [](GameTest& fixture) {
        auto& root = fixture.root();
        // Keep the rock probe outside the foundation's blend skirt, including
        // its wrapped image on the other side of the world.
        Vec2U const size{1024, 64};
        Biome biome;
        biome.mainBlock = 7;
        biome.materialHueShift = 13;
        auto stored = biome.to_json();
        ASSERT_TRUE(stored);
        WorldRegion region;
        region.blockBiomeIndex = region.environmentBiomeIndex = 1;
        region.terrainSelectorIndex = 1;
        auto left = region.to_json();
        region.blockBiomeIndex = 2;
        auto layout = WorldLayout::create(
            root, weighting_layout_store(size, 0, {weighting_layer(0, {left, region.to_json()}, {512})},
                                         {*stored, *stored},
                                         {weighting_selector(size, "constant", {{"value", 1}})}));
        ASSERT_TRUE(layout) << layout.error().what();
        auto world = WorldTemplate::create(root, size);
        ASSERT_TRUE(world) << world.error().what();
        (*world)->set_world_layout(std::move(*layout));
        (*world)->add_custom_space_region(PolyF(RectF(14, 14, 18, 18)));
        auto revision = (*world)->block_revision();
        auto seed = (*world)->seed_for(16, 16);
        auto snapshot = (*world)->generation_snapshot();

        // Sample only after edits, so an old cache hit cannot mask aliased records.
        ASSERT_TRUE((*world)->set_layer_environment_biome({768, 16}));
        auto changed = (*world)->block_revision();
        EXPECT_NE(changed, revision);
        (*world)->clear_custom_terrains();
        EXPECT_NE((*world)->block_revision(), changed);
        auto live = (*world)->block_info(16, 16);
        ASSERT_TRUE(live);
        EXPECT_TRUE(live->terrain);
        EXPECT_EQ(live->environmentBiomeIndex, 2);
        (*world)->set_world_layout({});
        world->reset();

        EXPECT_EQ(snapshot->block_revision(), revision);
        EXPECT_EQ(snapshot->seed_for(16, 16), seed);
        WorldTemplate::BlockSampler reader(*snapshot);
        auto space = reader.block_info(16, 16);
        auto solid = reader.block_info(-256, 16);
        ASSERT_TRUE(space && solid);
        EXPECT_TRUE(solid->terrain);
        EXPECT_FALSE(space->terrain);
        EXPECT_EQ(space->environmentBiomeIndex, 1);
        EXPECT_EQ(solid->blockBiomeIndex, 2);
        EXPECT_EQ(solid->environmentBiomeIndex, 1);
        EXPECT_EQ(solid->foreground, biome.mainBlock);
        auto hue = snapshot->biome_material_hue_shift(solid->blockBiomeIndex, solid->foreground);
        ASSERT_TRUE(hue);
        EXPECT_EQ(*hue, biome.materialHueShift);
    });

const GameTestRegistration WRAPPED_FOUNDATION_CACHE(
    "WorldTemplate", "WrappedFoundationEditsPreserveUnrelatedSamples", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(write_test_assets(overlay, {{"preload.config", "[]"},
                                                {"world_template.config",
                                                 R"({"blockCacheSize":65536,"customTerrainBlendSize":2,
                                                     "customTerrainBlendWeight":100})"}}));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        Vec2U const size{513, 97};
        auto world = WorldTemplate::create(**root, size);
        ASSERT_TRUE(world) << world.error().what();
        auto layout = WorldLayout::create(
            **root, weighting_layout_store(size, 0, {weighting_layer(0, {WorldRegion{}.to_json()})}));
        ASSERT_TRUE(layout) << layout.error().what();
        (*world)->set_world_layout(std::move(*layout));
        (*world)->enable_sampling_profile();

        auto check = [&](int x, int y, bool solid) {
            auto block = (*world)->block_info(x, y);
            ASSERT_TRUE(block) << block.error().what();
            EXPECT_EQ(block->terrain, solid) << x << "," << y;
        };
        auto unchanged = [&] {
            check(8, 32, false);
            check(0, 45, false);
            check(256, 32, false);
        };
        auto checkReuse = [&] {
            (void)(*world)->take_sampling_stats();
            unchanged();
            EXPECT_EQ((*world)->take_sampling_stats().hits, 3u);
        };
        unchanged();
        for (int x : {-3, -1, 0, 3})
            check(x, 32, false);
        check(0, 35, false);

        (*world)->add_custom_terrain_region(PolyF(RectF(-2, 30, 2, 34)));
        checkReuse();
        for (int x : {510, 512, 513, 516})
            check(x, 32, true);
        check(0, 35, true);

        // The space mark cancels the solid center in both images, not the east skirt.
        (*world)->add_custom_space_region(PolyF(RectF(511, 31, 513, 33)));
        checkReuse();
        check(-1, 32, false);
        check(0, 32, false);
        check(3, 32, true);
        auto saved = (*world)->store();
        ASSERT_TRUE(saved) << saved.error().what();
        auto restored = WorldTemplate::create(**root, *saved);
        ASSERT_TRUE(restored) << restored.error().what();
        for (int x = -4; x <= 4; ++x) {
            for (int y = 28; y <= 36; ++y) {
                auto live = (*world)->block_info(x, y);
                auto cold = (*restored)->block_info(x + 513, y);
                ASSERT_TRUE(live && cold);
                EXPECT_EQ(live->to_json(), cold->to_json()) << x << "," << y;
            }
        }

        (*world)->clear_custom_terrains();
        checkReuse();
        check(3, 32, false);
        check(0, 35, false);
    });

const GameTestRegistration BIOME_MIXED_SITES(
    "WorldTemplate", "MixedDistributionsKeepOneWinnerAndOnlySampleEligibleSites",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt);
        Biome biome;
        biome.mainBlock = *dirt;
        for (std::string_view mode : {"floor", "ceiling", "background"}) {
            auto configured =
                BiomeItemDistribution::create(root,
                                              JsonObject{{"type", "microdungeon"},
                                                         {"mode", String(mode)},
                                                         {"microdungeons", JsonArray{"test"}},
                                                         {"distribution",
                                                          JsonObject{{"type", "random"},
                                                                     {"blockProbability", 1}}}},
                                              84);
            ASSERT_TRUE(configured);
            auto stored = configured->to_json();
            ASSERT_TRUE(stored);
            auto mixed =
                stored->set("randomItems", JsonArray{JsonArray{"microDungeon", JsonArray{"test"}},
                                                     JsonArray{"treasureBoxSet", "chest"}});
            ASSERT_TRUE(mixed);
            auto distribution = BiomeItemDistribution::create(**assets, *mixed);
            ASSERT_TRUE(distribution);
            if (distribution->mode() == BiomePlacementMode::Floor)
                biome.surfacePlaceables.itemDistributions.push_back(*distribution);
            biome.undergroundPlaceables.itemDistributions.push_back(std::move(*distribution));
        }
        auto encoded = biome.to_json();
        ASSERT_TRUE(encoded);
        Vec2U const size{64, 32};
        WorldRegion region;
        region.blockBiomeIndex = 1;
        auto air = region.to_json();
        region.terrainSelectorIndex = 1;
        auto rock = region.to_json();
        region.foregroundCaveSelectorIndex = 1;
        auto cave = region.to_json();
        auto layout =
            WorldLayout::create(root,
                                weighting_layout_store(size, 0,
                                                       {weighting_layer(0, {rock}, {}),
                                                        weighting_layer(8, {cave}, {}),
                                                        weighting_layer(11, {rock}, {}),
                                                        weighting_layer(16, {air}, {})},
                                                       {*encoded},
                                                       {weighting_selector(size, "constant",
                                                                           {{"value", 1000}})}));
        ASSERT_TRUE(layout) << layout.error().what();
        auto world = WorldTemplate::create(root, size);
        ASSERT_TRUE(world);
        (*world)->set_world_layout(*layout);

        unsigned dungeons = 0, decorations = 0;
        WorldTemplate::BlockSampler reader(**world);
        for (int x = 0; x < 64; ++x) {
            // Both neighbors of the cave lie outside the sampled column.
            std::array<WorldTemplate::BlockInfo, 3> column;
            for (int y = 8; y <= 10; ++y) {
                auto block = reader.block_info(x, y);
                ASSERT_TRUE(block);
                column[y - 8] = *block;
            }
            for (int y : {0, 7, 8, 9, 10, 11, 15, 16, 17, 31}) {
                Vec2I pos{x, y};
                auto sites = (*world)->biome_item_sites_at(pos);
                ASSERT_TRUE(sites);
                if (y >= 8 && y <= 10) {
                    auto cached = reader.biome_item_sites_at(pos, 8, column);
                    ASSERT_TRUE(cached);
                    EXPECT_EQ(cached->caveFloor, sites->caveFloor);
                    EXPECT_EQ(cached->caveCeiling, sites->caveCeiling);
                    EXPECT_EQ(cached->caveBackground, sites->caveBackground);
                }
                EXPECT_EQ(bool(sites->surface), y == 16);
                EXPECT_EQ(bool(sites->caveFloor), y == 8);
                EXPECT_EQ(bool(sites->caveBackground), y >= 8 && y <= 10);
                EXPECT_EQ(bool(sites->caveCeiling), y == 10);
                List<WorldTemplate::MicroDungeonItem> anchors;
                List<BiomeItemPlacement> ordinary;
                ASSERT_TRUE((*world)->append_micro_dungeons(pos, *sites, anchors));
                ASSERT_TRUE((*world)->append_decorations(pos, *sites, ordinary));
                // Compare each split pass to selection from the intact mixed pool.
                unsigned expectedAnchors = 0, expectedOrdinary = 0;
                for (auto const& distribution : biome.undergroundPlaceables.itemDistributions) {
                    auto mode = distribution.mode();
                    if (!((mode == BiomePlacementMode::Floor && (y == 8 || y == 16)) ||
                          (mode == BiomePlacementMode::Ceiling && y == 10) ||
                          (mode == BiomePlacementMode::Background && y >= 8 && y <= 10)))
                        continue;
                    auto selected = distribution.item_at(x, y);
                    ASSERT_TRUE(selected && *selected);
                    if (std::holds_alternative<MicroDungeonNames>((*selected)->get()))
                        ++expectedAnchors;
                    else
                        ++expectedOrdinary;
                }
                EXPECT_EQ(anchors.size(), expectedAnchors);
                EXPECT_EQ(ordinary.size(), expectedOrdinary);
                dungeons += expectedAnchors;
                decorations += expectedOrdinary;
            }
        }
        EXPECT_GT(dungeons, 0u);
        EXPECT_GT(decorations, 0u);
    });

const GameTestRegistration COMPACT_CANDIDATES_RETAIN_NAMES(
    "WorldTemplate", "CompactCandidatesRetainNamesAcrossSourceReplacement", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto oceanDungeon = [&](String name) {
            return BiomeItemDistribution::create(root,
                                                 JsonObject{{"mode", "ocean"},
                                                            {"priority", 0.5},
                                                            {"type", "microdungeon"},
                                                            {"microdungeons",
                                                             JsonArray{std::move(name)}},
                                                            {"distribution",
                                                             JsonObject{{"type", "random"},
                                                                        {"blockProbability", 1}}}},
                                                 42);
        };
        auto natural = oceanDungeon("natural-anchor");
        auto queued = oceanDungeon("queued-anchor");
        auto ordinary =
            BiomeItemDistribution::create(root,
                                          JsonObject{{"mode", "ocean"},
                                                     {"priority", 0.5},
                                                     {"type", "treasureBox"},
                                                     {"treasureBoxSets", JsonArray{"unused"}},
                                                     {"distribution",
                                                      JsonObject{{"type", "random"},
                                                                 {"blockProbability", 1}}}},
                                          43);
        if (!fixture.check(natural && queued && ordinary, "create three guaranteed ocean samples"))
            return;

        Biome biome;
        biome.surfacePlaceables.itemDistributions.push_back(std::move(*ordinary));
        biome.surfacePlaceables.itemDistributions.push_back(std::move(*natural));
        auto storedBiome = biome.to_json();
        if (!fixture.check(storedBiome.has_value(), "store the natural placement distributions"))
            return;

        WorldRegion region;
        region.blockBiomeIndex = 1;
        region.regionLiquids.oceanLiquid = 1;
        region.regionLiquids.oceanLiquidLevel = 5;
        auto layout =
            WorldLayout::create(root,
                                JsonObject{{"worldSize", JsonArray{16, 16}},
                                           {"biomes", JsonArray{std::move(*storedBiome)}},
                                           {"terrainSelectors", JsonArray{}},
                                           {"layers",
                                            JsonArray{JsonObject{{"yStart", 0},
                                                                 {"boundaries", JsonArray{}},
                                                                 {"cells",
                                                                  JsonArray{region.to_json()}}}}},
                                           {"regionBlending", 1},
                                           {"playerStartSearchRegions", JsonArray{}}});
        auto world = WorldTemplate::create(root, Vec2U(16, 16));
        if (!fixture.check(layout && world, "build a world template with an ocean site"))
            return;
        (*world)->set_world_layout(std::move(*layout));
        auto source = (*world)->biome(1);
        if (!fixture.check(source && *source, "read the original biome owner"))
            return;
        std::weak_ptr<Biome const> naturalOwner = *source;
        auto observeNames = [](BiomeItemDistribution const& distribution,
                               int x) -> std::weak_ptr<StringSet const> {
            auto sample = distribution.item_at(x, 5);
            if (!sample || !*sample)
                return {};
            auto const& item = (**sample).get();
            if (!std::holds_alternative<MicroDungeonNames>(item))
                return {};
            return std::get<MicroDungeonNames>(item).names;
        };
        auto naturalNames = observeNames((*source)->surfacePlaceables.itemDistributions[1], 12);
        auto queuedNames = observeNames(*queued, -4);
        if (!fixture.check(!naturalNames.expired() && !queuedNames.expired(),
                           "observe both immutable dungeon-name sets"))
            return;
        source->reset();

        List<BiomeItemDistribution> distributions;
        distributions.push_back(std::move(*queued));
        Vec2I const position{-4, 5};
        auto sites = (*world)->biome_item_sites_at(position);
        ASSERT_TRUE(sites && sites->ocean);
        List<WorldTemplate::MicroDungeonItem> candidates;
        ASSERT_TRUE((*world)->append_micro_dungeons(position, *sites, candidates));
        ASSERT_TRUE(
            (*world)->append_micro_dungeons(position, *sites, candidates, 1, distributions));
        ASSERT_EQ(candidates.size(), 2u);
        List<BiomeItemPlacement> decorations;
        ASSERT_TRUE((*world)->append_decorations(position, *sites, decorations));
        ASSERT_EQ(decorations.size(), 1u);
        EXPECT_TRUE(std::holds_alternative<TreasureBoxSet>(decorations[0].item));
        EXPECT_EQ(decorations[0].position, Vec2I(12, 5));
        auto above = (*world)->biome_item_sites_at({-4, 6});
        ASSERT_TRUE(above);
        ASSERT_TRUE((*world)->append_micro_dungeons({-4, 6}, *above, candidates, 1, distributions));
        ASSERT_TRUE((*world)->append_decorations({-4, 6}, *above, decorations));
        EXPECT_EQ(candidates.size(), 2u);
        EXPECT_EQ(decorations.size(), 1u);

        (*world)->set_world_layout({});
        distributions.clear();
        if (!fixture
                 .check(naturalOwner.expired() && !naturalNames.expired() && !queuedNames.expired(),
                        "retained candidates keep their name sets, not the original distributions"))
            return;
        fixture.check(candidates[0].position == Vec2I(12, 5) && candidates[0].priority == 0.5f &&
                          candidates[0].queueOrder == 0 && candidates[0].dungeonNames &&
                          candidates[0].dungeonNames->contains("natural-anchor"),
                      "natural candidate uses wrapped coordinates and keeps its original names");
        fixture.check(candidates[1].position == Vec2I(-4, 5) && candidates[1].queueOrder == 1 &&
                          candidates[1].dungeonNames &&
                          candidates[1].dungeonNames->contains("queued-anchor"),
                      "queued candidate keeps its raw sampling coordinates and original names");
        candidates.clear();
        fixture.check(naturalNames.expired() && queuedNames.expired(),
                      "the last candidates release both name sets");
    });

// This configured asset/math-profile baseline catches unintended world changes.
// Independently constructed worlds must also agree. Update the fixed hash only
// for an intentional generation contract change, not to hide nondeterminism.
const GameTestRegistration FIXED_COORDINATE_GENERATION_IS_DETERMINISTIC(
    "WorldSnapshot", "FixedCoordinateGenerationIsDeterministic", [](GameTest& fixture) {
        auto storagePath = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(storagePath) << storagePath.error().what();
        auto finallyGuard =
            make_scope_exit([&storagePath]() { EXPECT_TRUE(File::remove_all(*storagePath)); });
        auto celestialDatabase =
            CelestialMasterDatabase::create(fixture.root(),
                                            File::relative_to(*storagePath, "universe.chunks"));
        ASSERT_TRUE(celestialDatabase) << celestialDatabase.error().what();
        auto closeDatabase = make_scope_exit([&]() { EXPECT_TRUE((*celestialDatabase)->close()); });

        // Find a real planet: the celestial generator places systems sparsely, and a
        // hand picked coordinate is most likely empty.
        auto systems =
            (*celestialDatabase)->scan_systems(RectI::with_size(Vec2I(0, 0), Vec2I(32, 32)));
        ASSERT_TRUE(systems) << systems.error().what();
        ASSERT_FALSE(systems->empty());
        std::optional<CelestialCoordinate> coordinate;
        for (auto const& system : *systems) {
            auto children = (*celestialDatabase)->children(system);
            ASSERT_TRUE(children) << children.error().what();
            for (auto const& child : *children) {
                auto parameters = (*celestialDatabase)->parameters(child);
                ASSERT_TRUE(parameters) << parameters.error().what();
                if (child.is_planetary_body() && *parameters) {
                    coordinate = child;
                    break;
                }
            }
            if (coordinate)
                break;
        }
        ASSERT_TRUE(coordinate.has_value()) << "no planetary body found in the scanned region";
        // A separate template for the surface level: a template handed to a WorldServer
        // is modified by world generation.
        auto surfaceTemplate =
            WorldTemplate::create(fixture.root(), *coordinate, *celestialDatabase);
        ASSERT_TRUE(surfaceTemplate) << surfaceTemplate.error().what();
        auto surfaceLevel = (*surfaceTemplate)->surface_level();

        auto makeWorld = [&]() -> std::expected<std::shared_ptr<WorldServer>, StarException> {
            auto worldTemplate =
                WorldTemplate::create(fixture.root(), *coordinate, *celestialDatabase);
            if (!worldTemplate)
                return std::unexpected(std::move(worldTemplate.error()));
            auto storage = File::ephemeral_file(fixture.root().random());
            if (!storage)
                return std::unexpected(std::move(storage.error()));
            return WorldServer::create(fixture.root(), *worldTemplate, std::move(*storage));
        };
        auto firstWorld = makeWorld();
        ASSERT_TRUE(firstWorld) << firstWorld.error().what();
        auto closeFirst = make_scope_exit([&]() { EXPECT_TRUE((*firstWorld)->close()); });
        auto secondWorld = makeWorld();
        ASSERT_TRUE(secondWorld) << secondWorld.error().what();
        auto closeSecond = make_scope_exit([&]() { EXPECT_TRUE((*secondWorld)->close()); });

        auto firstHash = sample_world(**firstWorld, surfaceLevel);
        ASSERT_TRUE(firstHash) << firstHash.error().what();
        auto secondHash = sample_world(**secondWorld, surfaceLevel);
        ASSERT_TRUE(secondHash) << secondHash.error().what();
        auto reported = Star::print(*stderr, "WorldSnapshot: {} hashes to 0x{:x}\n",
                                    coordinate->id(), *firstHash);
        ASSERT_TRUE(reported) << reported.error().what();

        EXPECT_EQ(*firstHash, *secondHash);
        // Bounded WeightedPool selection intentionally changes old dungeon choices.
        EXPECT_EQ(*firstHash, 0xc45d53a5d2740da5ull) << "update the expected hash (printed above)";
    });

const GameTestRegistration
    SHIP_WORLD_IS_DETERMINISTIC("WorldSnapshot", "ShipWorldIsDeterministic", [](GameTest& fixture) {
        // The ship uses a blank layout. Check the actual hull and its surrounding
        // air independently of the amount of speculative terrain preparation.
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto speciesShips = (*assets)->json("/universe_server.config:speciesShips");
        ASSERT_TRUE(speciesShips) << speciesShips.error().what();
        auto humanShips = speciesShips->get("human");
        ASSERT_TRUE(humanShips) << humanShips.error().what();
        auto shipPaths = humanShips->as<StringList>();
        ASSERT_TRUE(shipPaths) << shipPaths.error().what();
        ASSERT_FALSE(shipPaths->empty());
        auto shipStructure = WorldStructure::create(fixture.root(), (*shipPaths)[0]);
        ASSERT_TRUE(shipStructure) << shipStructure.error().what();
        Vec2U worldSize(2048, 2048);
        auto jWorldSize = shipStructure->config_value("worldSize");
        ASSERT_TRUE(jWorldSize) << jWorldSize.error().what();
        if (*jWorldSize) {
            auto size = jWorldSize->as<Vec2U>();
            ASSERT_TRUE(size) << size.error().what();
            worldSize = *size;
        }

        auto makeWorld = [&](WorldStructure structure)
            -> std::expected<std::shared_ptr<WorldServer>, StarException> {
            auto storage = File::ephemeral_file(fixture.root().random());
            if (!storage)
                return std::unexpected(std::move(storage.error()));
            auto world = WorldServer::create(fixture.root(), worldSize, std::move(*storage));
            if (!world)
                return std::unexpected(std::move(world.error()));
            auto structureSet = (*world)->set_central_structure(std::move(structure));
            if (!structureSet)
                return std::unexpected(std::move(structureSet.error()));
            return *world;
        };
        auto firstWorld = makeWorld(*shipStructure);
        ASSERT_TRUE(firstWorld) << firstWorld.error().what();
        auto closeFirst = make_scope_exit([&]() { EXPECT_TRUE((*firstWorld)->close()); });
        auto secondWorld = makeWorld(std::move(*shipStructure));
        ASSERT_TRUE(secondWorld) << secondWorld.error().what();
        auto closeSecond = make_scope_exit([&]() { EXPECT_TRUE((*secondWorld)->close()); });

        // The ship structure is placed around the middle of the world.
        Vec2I center((int)worldSize[0] / 2, (int)worldSize[1] / 2);
        auto sampleArea = RectI::with_size(center - Vec2I{160, 160}, {321, 321});
        ASSERT_TRUE((*firstWorld)->generate_region(sampleArea));
        ASSERT_TRUE((*secondWorld)->generate_region(sampleArea));
        auto const& hull = (*firstWorld)->central_structure().foreground_blocks();
        ASSERT_FALSE(hull.empty());
        for (auto const& block : hull) {
            auto tile = (*firstWorld)->get_server_tile(block.position);
            ASSERT_TRUE(tile) << tile.error().what();
            EXPECT_EQ(tile->get().foreground, block.materialId);
        }
        std::uint64_t firstHash = 0;
        std::uint64_t secondHash = 0;
        unsigned airTiles = 0;
        for (int x = -160; x <= 160; x += 16) {
            for (int y = -160; y <= 160; y += 16) {
                Vec2I position = center + Vec2I(x, y);
                auto firstTile = (*firstWorld)->get_server_tile(position);
                ASSERT_TRUE(firstTile) << firstTile.error().what();
                auto firstSample = tile_hash(position, firstTile->get());
                ASSERT_TRUE(firstSample) << firstSample.error().what();
                firstHash ^= *firstSample;
                auto secondTile = (*secondWorld)->get_server_tile(position);
                ASSERT_TRUE(secondTile) << secondTile.error().what();
                auto secondSample = tile_hash(position, secondTile->get());
                ASSERT_TRUE(secondSample) << secondSample.error().what();
                secondHash ^= *secondSample;
                EXPECT_NE(firstTile->get().foreground, NULL_MATERIAL_ID);
                EXPECT_NE(firstTile->get().background, NULL_MATERIAL_ID);
                if (firstTile->get().foreground == EMPTY_MATERIAL_ID)
                    ++airTiles;
            }
        }
        auto reported =
            Star::print(*stderr, "WorldSnapshot: ship world hashes to 0x{:x}\n", firstHash);
        ASSERT_TRUE(reported) << reported.error().what();

        EXPECT_GT(airTiles, 0u);
        EXPECT_EQ(firstHash, secondHash);
    });

const GameTestRegistration WORLD_WORKER_QUEUE(
    "WorldSnapshot", "WorkerDrainsInterleavedPacketsAndReportsOnlyDetachedClients",
    [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto worker = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
        ASSERT_TRUE(worker) << worker.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*worker)->close()); });
        constexpr ConnectionId FIRST = MIN_CLIENT_CONNECTION_ID;
        constexpr ConnectionId SECOND = FIRST + 1;
        for (auto id : {FIRST, SECOND}) {
            auto added = (*worker)->add_client(id, SpawnTargetPosition(1024, 1024), true, false,
                                               NetCompatibilityRules{});
            ASSERT_EQ(added, true);
        }
        auto before = (*worker)->snapshot();
        EXPECT_TRUE(before.roster->detached.empty());
        // Reconcile an admission change even if its enclosing action fails.
        auto failed = (*worker)->execute_action(
            [](WorldServerThread&, WorldServer& server) -> std::expected<void, StarException> {
                auto removed = server.remove_client(SECOND);
                if (!removed)
                    return std::unexpected(std::move(removed.error()));
                return std::unexpected(StarException("failure after detach"));
            });
        EXPECT_FALSE(failed);
        auto after = (*worker)->snapshot();
        EXPECT_GT(after.publication, before.publication);
        EXPECT_EQ(after.world, before.world);
        EXPECT_EQ(after.roster->detached, List<ConnectionId>{SECOND});
        EXPECT_TRUE(before.roster->detached.empty());

        auto property = [](int value) {
            return std::make_shared<UpdateWorldPropertiesPacket>(JsonObject{{"queueOrder", value}});
        };
        (*worker)->push_incoming_packet(FIRST, property(0));  // Before world acknowledgement.
        (*worker)->push_incoming_packets(FIRST, {std::make_shared<WorldStartAcknowledgePacket>(),
                                                 property(1)});
        (*worker)->push_incoming_packet(FIRST, property(2));
        auto final = (*worker)->remove_client(FIRST);
        ASSERT_TRUE(final) << final.error().what();
        List<Json> changes;
        for (auto const& packet : *final) {
            if (auto update = as<UpdateWorldPropertiesPacket>(packet)) {
                if (auto value = update->updatedProperties.find_ref("queueOrder"))
                    changes.push_back(value->get());
            }
        }
        EXPECT_EQ(changes, (List<Json>{1, 2}));
        ASSERT_TRUE((*worker)->remove_client(SECOND));
        EXPECT_TRUE((*worker)->snapshot().roster->detached.empty());
    });

const GameTestRegistration STOPPED_WORLD_RETAINS_CLIENTS_AND_EXPORTS_RECOVERABLE_CHUNKS(
    "WorldSnapshot", "StoppedWorldRetainsClientsAndExportsRecoverableChunks",
    [](GameTest& fixture) {
        auto storageResult = File::temporary_file(fixture.root().random());
        ASSERT_TRUE(storageResult) << storageResult.error().what();
        File const& storage = **storageResult;
        auto path = storage.file_name();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove(path)); });
        auto worldResult =
            WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storageResult));
        ASSERT_TRUE(worldResult) << worldResult.error().what();
        auto world = *worldResult;
        auto closeWorld = make_scope_exit([&]() { EXPECT_TRUE(world->close()); });
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto speciesShips = (*assets)->json("/universe_server.config:speciesShips");
        ASSERT_TRUE(speciesShips) << speciesShips.error().what();
        auto humanShips = speciesShips->get("human");
        ASSERT_TRUE(humanShips) << humanShips.error().what();
        auto shipPaths = humanShips->as<StringList>();
        ASSERT_TRUE(shipPaths) << shipPaths.error().what();
        ASSERT_FALSE(shipPaths->empty());
        auto structure = WorldStructure::create(fixture.root(), (*shipPaths)[0]);
        ASSERT_TRUE(structure) << structure.error().what();
        ASSERT_TRUE(world->set_central_structure(std::move(*structure)));
        ASSERT_TRUE(world->set_property("stopSaveRegression", Json(42)));

        auto threadResult =
            WorldServerThread::create(world, ClientShipWorldId(Uuid(fixture.root().random())));
        ASSERT_TRUE(threadResult) << threadResult.error().what();
        auto& thread = **threadResult;
        auto added =
            thread.add_client(MIN_CLIENT_CONNECTION_ID, SpawnTargetPosition(Vec2F(1024, 1024)),
                              true, false, NetCompatibilityRules{}, MAIN_CLIENT_WORLD_ID);
        ASSERT_TRUE(added) << added.error().what();
        ASSERT_TRUE(*added);
        ASSERT_TRUE(thread.start());
        ASSERT_TRUE(thread.stop());

        // UniverseServer still needs this list to migrate players after joining.
        ASSERT_TRUE(thread.has_client(MIN_CLIENT_CONNECTION_ID));
        EXPECT_EQ(thread.snapshot().roster->registered.size(), 1u);
        EXPECT_FALSE(thread.server_error_occurred());
        auto descriptor = ItemDescriptor::create("money", 7, Json());
        ASSERT_TRUE(descriptor) << descriptor.error().what();
        auto finalItem = std::make_shared<GiveItemPacket>(std::move(*descriptor));
        auto sent = world->send_packet(MIN_CLIENT_CONNECTION_ID, finalItem);
        ASSERT_TRUE(sent);

        // An asynchronous warp may wait for its destination.  Merely queueing it
        // must leave the stopped source alive, with its final outgoing queue intact.
        auto waitingChunks = thread.read_chunks();
        ASSERT_TRUE(waitingChunks) << waitingChunks.error().what();
        ASSERT_FALSE(waitingChunks->empty());
        ASSERT_TRUE(thread.has_client(MIN_CLIENT_CONNECTION_ID));
        ASSERT_TRUE(storage.is_open());

        // Ship/custom-world snapshots are exported after stop, before final close.
        ASSERT_TRUE(thread.unload_all(true));
        auto chunks = thread.read_chunks();
        ASSERT_TRUE(chunks) << chunks.error().what();
        ASSERT_FALSE(chunks->empty());
        ASSERT_FALSE(thread.server_error_occurred());
        auto finalPackets = thread.remove_client(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(finalPackets) << finalPackets.error().what();
        ASSERT_FALSE(finalPackets->empty());
        auto transport = LocalPacketSocket::open_pair();
        ASSERT_TRUE(transport.first->send_packets(std::move(*finalPackets)));
        auto delivered = transport.second->receive_packets();
        ASSERT_TRUE(delivered) << delivered.error().what();
        EXPECT_TRUE(delivered->contains(finalItem));
        ASSERT_FALSE(delivered->empty());
        EXPECT_EQ(delivered->back()->type(), PacketType::WorldStop);
        EXPECT_TRUE(thread.snapshot().roster->registered.empty());
        ASSERT_TRUE(thread.close());
        ASSERT_TRUE(thread.close());
        EXPECT_FALSE(thread.server_error_occurred());

        auto fromChunks = WorldServer::create(fixture.root(), *chunks);
        ASSERT_TRUE(fromChunks) << fromChunks.error().what();
        EXPECT_EQ((*fromChunks)->get_property("stopSaveRegression", Json()), Json(42));
        EXPECT_TRUE((*fromChunks)->close());

        auto reopened = File::open(path, IOMode::ReadWrite);
        ASSERT_TRUE(reopened) << reopened.error().what();
        auto fromFile = WorldServer::create(fixture.root(), std::move(*reopened));
        ASSERT_TRUE(fromFile) << fromFile.error().what();
        EXPECT_EQ((*fromFile)->get_property("stopSaveRegression", Json()), Json(42));
        EXPECT_TRUE((*fromFile)->close());
    });

const GameTestRegistration FACTORY_ISOLATES_FLAGS_USING_UNIVERSE_CATALOG(
    "WorldSnapshot", "FactoryIsolatesFlagsUsingUniverseCatalog", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto flagsPath = File::relative_to(overlay, "universeflags.config");
        ASSERT_TRUE(
            File::
                write_file(String(
                               R"({"factoryFlag":{"actions":[{"type":"placeDungeon",)"
                               R"("dungeonId":"factoryDungeon","targetInstance":"factoryInstance",)"
                               R"("targetPosition":[4,8]}]}})"),
                           flagsPath));

        auto createdRoot =
            create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto live = UniverseSettings::create(root);
        ASSERT_TRUE(live) << live.error().what();
        ASSERT_TRUE((*live)->set_flag("factoryFlag"));
        ASSERT_EQ((*live)->pull_pending_flag_actions().size(), 1u);

        // Reloading Root does not change the catalog already bound to the universe.
        ASSERT_TRUE(File::write_file(String("[]"), flagsPath));
        ASSERT_TRUE(root.reload());
        auto standaloneStorage = File::ephemeral_file(root.random());
        ASSERT_TRUE(standaloneStorage) << standaloneStorage.error().what();
        auto standalone = WorldServer::create(root, Vec2U(128, 128), std::move(*standaloneStorage));
        ASSERT_FALSE(standalone);
        EXPECT_TRUE(standalone.error().what().contains("/universeflags.config"));

        auto storage = File::temporary_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto path = (*storage)->file_name();
        auto removeStorage = make_scope_exit([&] { EXPECT_TRUE(File::remove(path)); });
        auto catalog = std::cref(**live);
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage), catalog);
        ASSERT_TRUE(world) << world.error().what();
        auto verifyIsolated = [&](WorldServer& server) {
            auto isolated = server.universe_settings();
            ASSERT_TRUE(isolated);
            EXPECT_NE(isolated->uuid(), (*live)->uuid());
            EXPECT_TRUE(isolated->flags().empty());
            EXPECT_TRUE(isolated->pull_pending_flag_actions().empty());
            ASSERT_TRUE(isolated->set_flag("factoryFlag"));
            auto actions = isolated->pull_pending_flag_actions();
            ASSERT_EQ(actions.size(), 1u);
            EXPECT_EQ(actions.front().dungeonId, "factoryDungeon");
            EXPECT_EQ(actions.front().targetInstance, "factoryInstance");
            EXPECT_EQ(actions.front().targetPosition, Vec2I(4, 8));
            EXPECT_TRUE((*live)->pull_pending_flag_actions().empty());
        };
        ASSERT_NO_FATAL_FAILURE(verifyIsolated(**world));
        auto initialUuid = (*world)->universe_settings()->uuid();
        auto chunks = (*world)->read_chunks();
        ASSERT_TRUE(chunks) << chunks.error().what();
        ASSERT_TRUE((*world)->close());

        auto fromChunks = WorldServer::create(root, *chunks, catalog);
        ASSERT_TRUE(fromChunks) << fromChunks.error().what();
        ASSERT_NO_FATAL_FAILURE(verifyIsolated(**fromChunks));
        EXPECT_NE((*fromChunks)->universe_settings()->uuid(), initialUuid);
        ASSERT_TRUE((*fromChunks)->close());

        auto reopened = File::open(path, IOMode::ReadWrite);
        ASSERT_TRUE(reopened) << reopened.error().what();
        auto fromFile = WorldServer::create(root, std::move(*reopened), catalog);
        ASSERT_TRUE(fromFile) << fromFile.error().what();
        ASSERT_NO_FATAL_FAILURE(verifyIsolated(**fromFile));
        EXPECT_NE((*fromFile)->universe_settings()->uuid(), initialUuid);
        (*fromFile)->set_universe_settings(*live);
        EXPECT_EQ((*fromFile)->universe_settings(), *live);
        EXPECT_TRUE((*fromFile)->universe_settings()->has_flag("factoryFlag"));
        ASSERT_TRUE((*fromFile)->close());
    });

const GameTestRegistration DELAYED_EXPLOSION_OUTLIVES_PROJECTILE(
    "ProjectileActions", "DelayedExplosionOutlivesProjectile", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto worldResult = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(worldResult) << worldResult.error().what();
        auto world = *worldResult;
        auto closeWorld = make_scope_exit([&]() { EXPECT_TRUE(world->close()); });
        Vec2I tilePosition(1024, 1024);
        ASSERT_TRUE(
            world->generate_region(RectI::with_size(tilePosition - Vec2I(4, 4), Vec2I(9, 9))));
        world->set_tile_protection_enabled(false);
        auto materialDatabase = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materialDatabase) << materialDatabase.error().what();
        auto dirt = (*materialDatabase)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        auto modified = world->modify_server_tile(tilePosition, true);
        ASSERT_TRUE(modified) << modified.error().what();
        ASSERT_TRUE(*modified);
        auto& tile = (*modified)->get();
        tile.foreground = *dirt;

        auto projectileDatabase = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(projectileDatabase) << projectileDatabase.error().what();
        auto config = Json::parse(R"({
    "actionOnReap": [{"action":"explosion","delaySteps":6,"foregroundRadius":2,
      "backgroundRadius":0,"explosiveDamageAmount":10000,"harvestLevel":99}],
    "actionOnHit": [], "actionOnTimeout": []
  })");
        ASSERT_TRUE(config) << config.error().what();
        auto projectileResult = (*projectileDatabase)->create_projectile("grenade", *config);
        ASSERT_TRUE(projectileResult) << projectileResult.error().what();
        auto projectile = *projectileResult;
        projectile->set_initial_position(Vec2F(tilePosition) + Vec2F(0.5f, 0.5f));
        projectile->set_initial_velocity(Vec2F());
        projectile->set_source_entity(4242, false);
        ASSERT_TRUE(world->add_entity(projectile));
        auto projectileId = projectile->entity_id();
        std::weak_ptr<Projectile> retired = projectile;
        ASSERT_TRUE(world->remove_entity(projectileId, true));
        projectile.reset();
        projectileResult->reset();
        ASSERT_TRUE(retired.expired());
        EXPECT_FALSE(world->entity(projectileId));

        ASSERT_TRUE(world->update(0.025f));
        EXPECT_EQ(world->material(tilePosition, TileLayer::Foreground), *dirt);
        auto damagedTile = world->get_server_tile(tilePosition);
        ASSERT_TRUE(damagedTile) << damagedTile.error().what();
        EXPECT_FALSE(damagedTile->get().foregroundDamage.dead());
        for (unsigned step = 0;
             step < 10 && world->material(tilePosition, TileLayer::Foreground) != EMPTY_MATERIAL_ID;
             ++step)
            ASSERT_TRUE(world->update(0.2f));
        EXPECT_EQ(world->material(tilePosition, TileLayer::Foreground), EMPTY_MATERIAL_ID);
    });

const GameTestRegistration FIRST_CONTACT_TRIGGERS_COLLISION_ACTION_ONCE(
    "ProjectileActions", "FirstContactTriggersCollisionActionOnce", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        world->set_spawning_enabled(false);
        world->set_tile_protection_enabled(false);
        Vec2I ground(1024, 1024);
        ASSERT_TRUE(world->generate_region(RectI::with_size(ground - Vec2I(4, 4), Vec2I(9, 9))));
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        auto attachment = world->modify_server_tile(ground, true);
        ASSERT_TRUE(attachment) << attachment.error().what();
        ASSERT_TRUE(*attachment);
        ASSERT_EQ((*attachment)->get().foreground, EMPTY_MATERIAL_ID);
        // As in the real material-isolation fixture, supply a background attachment:
        // forceModifyTile bypasses protection, not the normal adjacency requirement.
        (*attachment)->get().background = STRUCTURE_MATERIAL_ID;
        // Production placement derives foreground collision from the material.
        auto placed =
            world->force_modify_tile(ground,
                                     PlaceMaterial{TileLayer::Foreground, *dirt, MaterialHue(0)},
                                     true);
        ASSERT_TRUE(placed) << placed.error().what();
        ASSERT_TRUE(*placed);
        ASSERT_EQ(world->material(ground, TileLayer::Foreground), *dirt);
        auto solid = world->point_tile_collision(Vec2F(ground) + Vec2F(0.5f, 0.5f));
        ASSERT_TRUE(solid) << solid.error().what();
        ASSERT_TRUE(*solid);

        auto database = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto config = Json::parse(R"({
    "timeToLive":10, "bounces":-1, "power":0, "onlyHitTerrain":true,
    "scripts":[], "periodicActions":[],
    "actionOnReap":[], "actionOnHit":[], "actionOnTimeout":[],
    "movementSettings":{
      "mass":1, "collisionEnabled":true, "gravityEnabled":false,
      "frictionEnabled":false, "stickyCollision":true, "stickyForce":100,
      "maxMovementPerStep":1,
      "collisionPoly":[[-0.125,-0.125],[0.125,-0.125],[0.125,0.125],[-0.125,0.125]]
    },
    "actionOnCollide":[{
      "action":"projectile", "type":"grenade", "offset":[2,2], "direction":[1,0],
      "config":{
        "collisionActionMarker":true, "speed":0, "timeToLive":10,
        "power":0, "onlyHitTerrain":true, "scripts":[], "periodicActions":[],
        "actionOnCollide":[], "actionOnReap":[], "actionOnHit":[], "actionOnTimeout":[],
        "movementSettings":{"collisionEnabled":false,"gravityEnabled":false}
      }
    }]
  })");
        ASSERT_TRUE(config) << config.error().what();
        auto madeProjectile = (*database)->create_projectile("grenade", *config);
        ASSERT_TRUE(madeProjectile) << madeProjectile.error().what();
        auto projectile = *madeProjectile;
        projectile->set_initial_position(Vec2F(ground) + Vec2F(0.5f, 1.5f));
        projectile->set_initial_velocity(Vec2F(0, -20));
        projectile->set_source_entity(4242, false);
        ASSERT_TRUE(world->add_entity(projectile));
        auto projectileId = projectile->entity_id();
        auto markerCount = [&]() -> std::expected<unsigned, StarException> {
            unsigned count = 0;
            for (auto entityId : world->entity_ids()) {
                if (auto entity = world->get<Projectile>(entityId)) {
                    auto marker = entity->config_value("collisionActionMarker", false);
                    if (!marker)
                        return std::unexpected(std::move(marker.error()));
                    if (*marker == Json(true))
                        ++count;
                }
            }
            return count;
        };
        auto before = markerCount();
        ASSERT_TRUE(before) << before.error().what();
        EXPECT_EQ(*before, 0u);

        // This first movement crosses the tile top. Sticky contact keeps the parent
        // alive; no earlier non-colliding update initializes the collision-edge state.
        ASSERT_TRUE(world->update(0.025f));
        ASSERT_TRUE(world->entity(projectileId));
        EXPECT_GT(projectile->position()[1], 1025.0f);
        EXPECT_LT(projectile->position()[1], 1025.5f);
        auto firstStep = markerCount();
        ASSERT_TRUE(firstStep) << firstStep.error().what();
        EXPECT_EQ(*firstStep, 0u);  // tickShared consumes the collision event next tick.

        ASSERT_TRUE(world->update(0.025f));
        auto firstAction = markerCount();
        ASSERT_TRUE(firstAction) << firstAction.error().what();
        ASSERT_EQ(*firstAction, 1u);
        auto contactPosition = projectile->position();
        for (unsigned tick = 0; tick < 5; ++tick) {
            ASSERT_TRUE(world->update(0.025f));
            ASSERT_TRUE(world->entity(projectileId));
            EXPECT_NEAR(projectile->position()[0], contactPosition[0], 0.001f);
            EXPECT_NEAR(projectile->position()[1], contactPosition[1], 0.001f);
            auto continuedContact = markerCount();
            ASSERT_TRUE(continuedContact) << continuedContact.error().what();
            EXPECT_EQ(*continuedContact, 1u)
                << "continuous contact must not retrigger actionOnCollide";
        }
        EXPECT_EQ(world->material(ground, TileLayer::Foreground), *dirt);
    });

Root::Settings projectile_dispatch_settings(GameTest& fixture, String const& directory,
                                            String const& overlay) {
    auto settings = private_root_settings(fixture.root_settings(), directory, overlay);
    settings.mixRandomEntropy = false;
    return settings;
}

Json projectile_dispatch_child(int marker) {
    return JsonObject{{"action", "projectile"},
                      {"type", "grenade"},
                      {"direction", JsonArray{1, 0}},
                      {"config",
                       JsonObject{{"dispatchMarker", marker},
                                  {"speed", 0},
                                  {"power", 0},
                                  {"timeToLive", 10},
                                  {"scripts", JsonArray{}},
                                  {"periodicActions", JsonArray{}},
                                  {"actionOnCollide", JsonArray{}},
                                  {"actionOnReap", JsonArray{}},
                                  {"actionOnHit", JsonArray{}},
                                  {"actionOnTimeout", JsonArray{}},
                                  {"movementSettings", JsonObject{{"collisionEnabled", false},
                                                                  {"gravityEnabled", false}}}}}};
}

const GameTestRegistration NATIVE_FLIGHT_EXPIRY(
    "ProjectileLifecycle", "NativeFlightPublishesMotionBeforeReapAndKeepsLuaAuthority",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "overlay");
        ASSERT_TRUE(File::create_directory(overlay));
        auto write = [&](String const& name, String const& contents) {
            return File::write_file(contents, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(write("_metadata", R"({"name":"native_flight"})"));
        ASSERT_TRUE(write("flight.projectile", R"({
          "projectileName":"flightFixture", "image":"unused.png",
          "emitters":["flightPulse"], "damagePoly":[[0,0],[8,0],[0,8]]
        })"));
        ASSERT_TRUE(
            write("flight.effectsource", R"({"kind":"flightPulse","definition":{"duration":1}})"));
        ASSERT_TRUE(write("authority.lua", R"(
            local ticks = 0
            function update(dt)
              ticks = ticks + 1
              projectile.setPower(ticks + 40)
            end
            function shouldDestroy() return ticks >= 2 end
        )"));
        auto root = Root::create(projectile_dispatch_settings(fixture, *directory, overlay));
        ASSERT_TRUE(root) << root.error().what();
        auto file = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(file);
        auto created = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*file));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        world.set_spawning_enabled(false);
        auto catalog = (*root)->content().get<ProjectileDatabase>();
        ASSERT_TRUE(catalog);
        constexpr float DT = 1.0f / 32;
        auto pulse = projectile_dispatch_child(1).as<JsonObject>();
        ASSERT_TRUE(pulse);
        (*pulse)["time"] = 0;
        (*pulse)["repeat"] = false;
        JsonObject params{{"timeToLive", DT * 2},
                          {"referenceVelocity", JsonArray{2, 0}},
                          {"acceleration", 8},
                          {"power", 7},
                          {"scripts", JsonArray{}},
                          {"movementSettings", JsonObject{{"mass", 1},
                                                          {"collisionEnabled", false},
                                                          {"frictionEnabled", false},
                                                          {"gravityEnabled", false}}},
                          {"periodicActions", JsonArray{std::move(*pulse)}},
                          {"actionOnReap", JsonArray{projectile_dispatch_child(2)}},
                          {"actionOnTimeout", JsonArray{projectile_dispatch_child(3)}},
                          {"actionOnHit", JsonArray{projectile_dispatch_child(4)}}};
        auto native = (*catalog)->create_projectile("flightFixture", params);
        ASSERT_TRUE(native);
        params["timeToLive"] = DT;
        params["scripts"] = JsonArray{"/authority.lua"};
        params["periodicActions"] = JsonArray{};
        params["actionOnTimeout"] = JsonArray{};
        params["actionOnReap"] = JsonArray{};
        auto scripted = (*catalog)->create_projectile("flightFixture", params);
        ASSERT_TRUE(scripted);
        for (auto const& shot : {*native, *scripted}) {
            shot->set_initial_position({1024, 1024});
            shot->set_initial_velocity({10, 0});
            ASSERT_TRUE(world.add_entity(shot));
        }
        auto first = (*native)->entity_id();
        auto second = (*scripted)->entity_id();
        auto unpublished = (*native)->snapshot_net_state();
        ASSERT_TRUE(unpublished);
        auto markers = [&] {
            std::array<int, 4> counts{};
            for (auto id : world.entity_ids()) {
                if (auto shot = world.get<Projectile>(id)) {
                    auto tag =
                        shot->config_value("dispatchMarker", 0).and_then(&Json::as<std::int64_t>);
                    if (tag && *tag >= 1 && *tag <= 4)
                        ++counts[*tag - 1];
                }
            }
            return counts;
        };
        auto step = world.update(DT);
        ASSERT_TRUE(step) << step.error().what();
        ASSERT_TRUE(world.entity(first));
        ASSERT_TRUE(world.entity(second));  // Lua vetoes expiry despite its shorter TTL.
        EXPECT_EQ(markers(), (std::array{1, 0, 0, 0}));
        EXPECT_GT((*native)->movement_controller().velocity()[0], 10.0f);
        EXPECT_GT((*native)->position()[0], 1024.0f);
        EXPECT_EQ((*native)->position(), (*scripted)->position());
        EXPECT_EQ((*native)->movement_controller().velocity(),
                  (*scripted)->movement_controller().velocity());
        auto sources = (*native)->damage_sources();
        auto scriptedSources = (*scripted)->damage_sources();
        ASSERT_TRUE(sources && scriptedSources && !sources->empty() && !scriptedSources->empty());
        ASSERT_EQ(sources->size(), 2u);
        for (auto const& source : *sources)
            EXPECT_EQ(source.damage, 7);
        EXPECT_EQ(scriptedSources->front().damage, 41);
        auto state = (*native)->snapshot_net_state();
        auto other = (*scripted)->snapshot_net_state();
        ASSERT_TRUE(state && other);
        EXPECT_EQ(state->first, other->first);
        // Restore a pre-publication full state, including an empty emitter
        // set. Native publication must resume even on the final live turn.
        ASSERT_TRUE((*native)->read_net_state(unpublished->first));
        ASSERT_TRUE((*scripted)->read_net_state(unpublished->first));

        step = world.update(DT);
        ASSERT_TRUE(step) << step.error().what();
        EXPECT_FALSE(world.entity(first));
        EXPECT_FALSE(world.entity(second));
        auto terminal = (*native)->snapshot_net_state();
        auto scriptedTerminal = (*scripted)->snapshot_net_state();
        ASSERT_TRUE(terminal && scriptedTerminal);
        EXPECT_EQ(terminal->first, scriptedTerminal->first);
        EXPECT_EQ(markers(), (std::array{1, 1, 1, 0}));
        ASSERT_TRUE(world.update(DT));
        EXPECT_EQ(markers(), (std::array{1, 1, 1, 0}));
    });

Json projectile_dispatch_reference(String const& file) {
    return JsonObject{{"action", "config"}, {"file", file}};
}

std::expected<void, StarException> write_projectile_action(Json const& action, String const& file) {
    auto serialized = action.repr();
    if (!serialized)
        return std::unexpected(std::move(serialized.error()));
    return File::write_file(*serialized, file);
}

const GameTestRegistration PROJECTILE_COLLISION_ACTION_CURSOR(
    "ProjectileLifecycle", "CollisionAndReapResumeNestedActionsWithoutReplay",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(File::create_directory(overlay).has_value(),
                           "create projectile action overlay"))
            return;

        auto dispatchFile = File::relative_to(overlay, "projectile-dispatch.config");
        auto repairFile = File::relative_to(overlay, "projectile-dispatch-repair.config");
        auto const repairAction =
            projectile_dispatch_reference("/projectile-dispatch-repair.config");
        auto const cycleAction = projectile_dispatch_reference("/PROJECTILE-DISPATCH.config:chain");
        Json document = JsonObject{
            {"mark", projectile_dispatch_child(1)},
            {"Mark", projectile_dispatch_child(3)},
            {"chain",
             JsonObject{{"action", "actions"},
                        {"list",
                         JsonArray{
                             projectile_dispatch_reference("/PROJECTILE-DISPATCH.config:mark"),
                             projectile_dispatch_reference("/projectile-dispatch.config:mark"),
                             JsonObject{{"action", "option"},
                                        {"options", JsonArray{repairAction, cycleAction}}},
                             projectile_dispatch_reference("/projectile-dispatch.config:Mark"),
                         }}}},
        };
        if (!fixture.check(write_projectile_action(document, dispatchFile).has_value(),
                           "write nested projectile actions") ||
            !fixture.check(write_projectile_action(cycleAction, repairFile).has_value(),
                           "write mixed-case indirect cycle"))
            return;

        auto createdRoot = Root::create(projectile_dispatch_settings(fixture, *directory, overlay));
        if (!fixture.check(createdRoot.has_value(),
                           createdRoot ? "create fixture Root" : createdRoot.error().what()))
            return;
        auto& root = **createdRoot;
        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(storage.has_value(), "create ephemeral server storage"))
            return;
        auto createdWorld = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        if (!fixture.check(createdWorld.has_value(),
                           createdWorld ? "create world" : createdWorld.error().what()))
            return;
        auto& world = **createdWorld;
        auto closeWorld = make_scope_exit(
            [&] { fixture.check(world.close().has_value(), "close projectile fixture world"); });
        world.set_spawning_enabled(false);
        world.set_tile_protection_enabled(false);
        Vec2I const ground(1024, 1024);
        if (!fixture.check(world
                               .generate_region(RectI::with_size(ground - Vec2I(4, 4), Vec2I(9, 9)))
                               .has_value(),
                           "generate collision fixture"))
            return;
        auto materials = root.content().get<MaterialDatabase>();
        auto tile = world.modify_server_tile(ground, true);
        if (!fixture.check(materials && tile && *tile, "load collision material and tile"))
            return;
        auto dirt = (*materials)->material_id("dirt");
        if (!fixture.check(dirt.has_value(), "find real dirt material"))
            return;
        (*tile)->get().background = STRUCTURE_MATERIAL_ID;
        auto placed =
            world.force_modify_tile(ground,
                                    PlaceMaterial{TileLayer::Foreground, *dirt, MaterialHue(0)},
                                    true);
        if (!fixture.check(placed && *placed, "place solid contact tile"))
            return;

        auto database = root.content().get<ProjectileDatabase>();
        if (!fixture.check(database.has_value(), "load projectile catalog"))
            return;
        auto motion = Json::parse(R"({
    "mass":1,"collisionEnabled":true,"gravityEnabled":false,"frictionEnabled":false,
    "stickyCollision":true,"stickyForce":100,"maxMovementPerStep":1,
    "collisionPoly":[[-0.125,-0.125],[0.125,-0.125],[0.125,0.125],[-0.125,0.125]]
  })");
        if (!fixture.check(motion.has_value(), "read stock sticky movement fixture"))
            return;
        auto source =
            (*database)
                ->create_projectile("grenade",
                                    JsonObject{{"timeToLive", 10},
                                               {"bounces", -1},
                                               {"power", 0},
                                               {"onlyHitTerrain", true},
                                               {"scripts", JsonArray{}},
                                               {"periodicActions", JsonArray{}},
                                               {"movementSettings", *motion},
                                               {"actionOnCollide",
                                                JsonArray{projectile_dispatch_reference(
                                                    "/projectile-dispatch.config:chain")}},
                                               {"actionOnReap",
                                                JsonArray{
                                                    JsonObject{{"action", "loop"},
                                                               {"count", 2},
                                                               {"body",
                                                                JsonArray{projectile_dispatch_child(
                                                                              4),
                                                                          repairAction,
                                                                          projectile_dispatch_child(
                                                                              5)}}}}},
                                               {"actionOnHit", JsonArray{}},
                                               {"actionOnTimeout",
                                                JsonArray{projectile_dispatch_child(6)}}});
        if (!fixture.check(source.has_value(),
                           source ? "create dispatch projectile" : source.error().what()))
            return;
        auto& projectile = **source;
        projectile.set_initial_position(Vec2F(ground) + Vec2F(0.5f, 1.5f));
        projectile.set_initial_velocity(Vec2F(0, -20));
        if (!fixture.check(world.add_entity(*source).has_value(), "register dispatch projectile"))
            return;

        auto markers = [&] {
            std::array<unsigned, 6> counts{};
            for (auto id : world.entity_ids()) {
                if (auto candidate = world.get<Projectile>(id)) {
                    auto marker = candidate->config_value("dispatchMarker", 0)
                                      .and_then(&Json::as<std::int64_t>);
                    if (fixture.check(marker.has_value(), "read child dispatch marker") &&
                        *marker > 0 && *marker <= 6)
                        ++counts[*marker - 1];
                }
            }
            return counts;
        };
        constexpr float DT = 0.025f;
        if (!fixture.check(projectile.update(DT, 1).has_value(), "sticky first contact succeeds") ||
            !fixture.check(markers() == std::array{0u, 0u, 0u, 0u, 0u, 0u},
                           "contact actions wait until the next tick"))
            return;
        std::uint64_t seed = 0;
        while (RandomSource(seed).uniform_uint(1) != 0)
            ++seed;
        RandomSource expected(seed);
        (void)expected.uniform_uint(1);
        root.random().seed(seed);
        auto failed = projectile.update(DT, 2);
        auto chain = failed ? std::string_view{} : std::string_view(failed.error().what());
        if (!fixture.check(!failed && chain.contains("Recursive projectile config action") &&
                               chain.contains("/projectile-dispatch.config:chain") &&
                               chain.contains("/projectile-dispatch-repair.config") &&
                               chain.contains("/PROJECTILE-DISPATCH.config:chain"),
                           "mixed-case indirect recursion reports the active chain") ||
            !fixture.check(markers() == std::array{2u, 0u, 0u, 0u, 0u, 0u},
                           "two sibling references each commit before the failure") ||
            !fixture.check(root.random().next_u64() == expected.next_u64(),
                           "only the selected option consumes RNG"))
            return;
        if (!fixture.check(write_projectile_action(projectile_dispatch_child(2), repairFile)
                               .has_value(),
                           "repair only the selected config"))
            return;
        ASSERT_TRUE(root.hot_reload());
        // Catalog validation is outside the action's RNG contract.
        expected.seed(seed);
        root.random().seed(seed);
        auto retried = projectile.update(DT, 3);
        if (!fixture.check(retried.has_value(),
                           retried ? "resume collision dispatch" : retried.error().what()) ||
            !fixture.check(root.random().next_u64() == expected.next_u64(),
                           "collision retry does not resample the option") ||
            !fixture.check(markers() == std::array{2u, 1u, 1u, 0u, 0u, 0u},
                           "resume selected config and case-sensitive JSON tail without replay"))
            return;
        if (!fixture.check(projectile.update(DT, 4).has_value(), "tick continued sticky contact") ||
            !fixture.check(markers() == std::array{2u, 1u, 1u, 0u, 0u, 0u},
                           "continuous contact does not retrigger"))
            return;

        if (!fixture.check(write_projectile_action(repairAction, repairFile).has_value(),
                           "install a direct cycle for reap"))
            return;
        ASSERT_TRUE(root.hot_reload());
        auto id = projectile.entity_id();
        auto failedReap = world.remove_entity(id, true);
        ASSERT_FALSE(failedReap);
        ASSERT_TRUE(failedReap.error().diagnostic_summary()->entity);
        EXPECT_EQ(failedReap.error().diagnostic_summary()->entity->id, id);
        EXPECT_EQ(failedReap.error().diagnostic_summary()->entity->stage, "destroy");
        if (!fixture.check(!failedReap && world.entity(id) == *source,
                           "failed master reap stays available for retry") ||
            !fixture.check(markers() == std::array{2u, 1u, 1u, 1u, 0u, 0u},
                           "preserve loop cursor and defer timeout"))
            return;
        if (!fixture.check(write_projectile_action(projectile_dispatch_child(2), repairFile)
                               .has_value(),
                           "repair reap config"))
            return;
        ASSERT_TRUE(root.hot_reload());
        auto reaped = world.remove_entity(id, true);
        fixture.check(reaped.has_value(),
                      reaped ? "resume and retire master projectile" : reaped.error().what());
        fixture.check(!world.entity(id) && markers() == std::array{2u, 3u, 1u, 2u, 2u, 1u},
                      "reap and timeout complete once, including the untouched loop iteration");
    });

Json projectile_dispatch_particle(String const& marker) {
    return JsonObject{{"action", "particle"},
                      {"specification", JsonObject{{"type", "text"},
                                                   {"text", marker},
                                                   {"timeToLive", 10},
                                                   {"ignoreWind", true},
                                                   {"collidesForeground", false},
                                                   {"collidesLiquid", false}}}};
}

struct ProjectileParticleSink : NullRenderCallback {
    std::expected<void, StarException> add_particle(Particle&& particle) override {
        if (particle.string == "sink-middle" && !rejected) {
            rejected = true;
            return std::unexpected(StarException("projectile particle sink refused middle event"));
        }
        accepted.push_back(std::move(particle.string));
        return {};
    }

    bool rejected = false;
    StringList accepted;
};

const GameTestRegistration PROJECTILE_SPAWN_AUDIO(
    "ProjectileActions", "ZeroTimeOneShotSurvivesReplicaStartupHiding", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        // Snap prediction to the injected heartbeat, independently of server uptime.
        Json interpolation = JsonObject{{"interpolationEnabled", true},
                                        {"stepLead", 7.5},
                                        {"stepTrackFactor", 1},
                                        {"stepMaxDistance", 0}};
        ASSERT_TRUE(write_projectile_action(JsonObject{{"interpolationSettings",
                                                        JsonObject{{"local", interpolation},
                                                                   {"normal", interpolation}}}},
                                            File::relative_to(overlay, "client.config.patch")));
        auto root = Root::create(projectile_dispatch_settings(fixture, *directory, overlay));
        ASSERT_TRUE(root) << root.error().what();
        TestClientWorld scene(**root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();
        auto catalog = (*root)->content().get<ProjectileDatabase>();
        ASSERT_TRUE(world && catalog);
        constexpr float DT = 1.0f / 32;
        ASSERT_TRUE(world->handle_incoming_packets({std::make_shared<StepUpdatePacket>(0.0)}));
        ASSERT_TRUE(world->update(DT));

        auto parameters = Json::parse(R"({
    "scripts":[], "power":0, "speed":0, "timeToLive":10, "animationCycle":-1,
    "movementSettings":{"collisionEnabled":false,"gravityEnabled":false},
    "periodicActions":[
      {"action":"sound","time":0,"repeat":false,"options":["/sfx/interface/voice_on.ogg"]},
      {"action":"sound","time":0,"repeat":true,"options":["/sfx/interface/voice_on.ogg"]}
    ]})");
        ASSERT_TRUE(parameters);
        auto donor = (*catalog)->create_projectile("grenade", *parameters);
        ASSERT_TRUE(donor) << donor.error().what();
        Vec2F origin = Vec2F(world->client_window().center()) + Vec2F(0.25f, 0.25f);
        (*donor)->set_initial_position(origin);
        (*donor)->set_initial_velocity({});
        auto store = (*donor)->net_store();
        auto state = (*donor)->write_net_state();
        ASSERT_TRUE(store && state);
        ASSERT_TRUE(world->handle_incoming_packets(
            {std::make_shared<EntityCreatePacket>(EntityType::Projectile, std::move(*store),
                                                  std::move(state->first), 16319)}));
        world->pull_pending_audio();
        // A static animation override must not reject the packet or suppress its timed actions.
        // Four ticks of lead: silence before reveal, both cues on reveal, then
        // only the repeat. Hidden repeating cues must not be replayed as a burst.
        for (int expected : {0, 0, 0, 2, 1, 1}) {
            ASSERT_TRUE(world->update(DT));
            auto sounds = world->pull_pending_audio();
            EXPECT_EQ(std::ranges::count_if(sounds,
                                            [&](auto const& sound) {
                                                return sound->position() == origin &&
                                                       sound->loops() == 0;
                                            }),
                      expected);
        }
    });

const GameTestRegistration PROJECTILE_RENDER_COMMIT(
    "ProjectileLifecycle", "ClientPublishesAcknowledgedEffectsOnMasterAndReplicaFailure",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(File::create_directory(overlay).has_value(),
                           "create client projectile action overlay"))
            return;
        auto repairFile = File::relative_to(overlay, "projectile-render-repair.config");
        auto repairAction = projectile_dispatch_reference("/projectile-render-repair.config");
        if (!fixture.check(write_projectile_action(repairAction, repairFile).has_value(),
                           "install failing render action"))
            return;

        auto createdRoot = Root::create(projectile_dispatch_settings(fixture, *directory, overlay));
        if (!fixture.check(createdRoot.has_value(),
                           createdRoot ? "create client Root" : createdRoot.error().what()))
            return;
        auto& root = **createdRoot;
        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();
        auto catalog = root.content().get<ProjectileDatabase>();
        if (!fixture.check(world && catalog, "load active client and projectile catalog"))
            return;
        world->set_async_lighting(false);
        world->set_full_bright(true);
        Vec2F const origin(world->client_window().center());
        auto makeProjectile = [&](JsonArray actions) {
            return (*catalog)
                ->create_projectile("grenade", JsonObject{{"timeToLive", 10},
                                                          {"power", 0},
                                                          {"onlyHitTerrain", true},
                                                          {"scripts", JsonArray{}},
                                                          {"periodicActions", JsonArray{}},
                                                          {"actionOnCollide", JsonArray{}},
                                                          {"actionOnHit", JsonArray{}},
                                                          {"actionOnTimeout", JsonArray{}},
                                                          {"actionOnReap", std::move(actions)},
                                                          {"movementSettings",
                                                           JsonObject{{"collisionEnabled", false},
                                                                      {"gravityEnabled", false}}}})
                .transform([&](std::shared_ptr<Projectile> projectile) {
                    projectile->set_initial_position(origin);
                    projectile->set_initial_velocity({});
                    return projectile;
                });
        };

        // Fault the sink itself while the action work is already complete; both
        // authorities must keep the rejected particle and the untouched suffix.
        for (auto mode : {EntityMode::Master, EntityMode::Slave}) {
            auto probe = makeProjectile({projectile_dispatch_particle("sink-prefix"),
                                         projectile_dispatch_particle("sink-middle"),
                                         projectile_dispatch_particle("sink-tail")});
            if (!fixture.check(probe && (*probe)->init(*world, 16318, mode),
                               "initialize projectile with a fault-injecting sink"))
                return;
            auto uninit = make_scope_exit([&] {
                fixture.check((*probe)->uninit().has_value(), "uninitialize isolated sink fixture");
            });
            ProjectileParticleSink sink;
            auto sinkRef = std::ref(static_cast<RenderCallback&>(sink));
            auto rejected = (*probe)->destroy(sinkRef);
            if (!fixture.check(!rejected && sink.accepted == StringList{"sink-prefix"},
                               "sink acknowledges only the first event") ||
                !fixture.check((*probe)->destroy(sinkRef).has_value(),
                               "retry the failed particle submission") ||
                !fixture.check((*probe)->destroy(sinkRef).has_value(),
                               "death dispatch is complete after success") ||
                !fixture.check(sink.accepted ==
                                   StringList{"sink-prefix", "sink-middle", "sink-tail"},
                               "retry commits the rejected event and tail once, in order"))
                return;
        }

        auto master = makeProjectile({projectile_dispatch_particle("master-prefix"), repairAction,
                                      projectile_dispatch_particle("master-tail")});
        auto donor = makeProjectile({projectile_dispatch_particle("replica-prefix"), repairAction,
                                     projectile_dispatch_particle("replica-tail")});
        if (!fixture.check(master && donor && world->add_entity(*master) && (*master)->is_master(),
                           "register the real client master projectile"))
            return;
        auto masterId = (*master)->entity_id();
        auto store = (*donor)->net_store();
        auto state = (*donor)->write_net_state();
        constexpr EntityId REPLICA_ID = 16319;
        if (!fixture.check(store && state, "encode replica projectile network state") ||
            !fixture.check(world
                               ->handle_incoming_packets(
                                   {std::make_shared<EntityCreatePacket>(EntityType::Projectile,
                                                                         std::move(*store),
                                                                         std::move(state->first),
                                                                         REPLICA_ID)})
                               .has_value(),
                           "publish projectile replica through the client packet path"))
            return;
        auto replica = world->entity(REPLICA_ID);
        if (!fixture.check(replica && replica->is_slave(), "install replica with slave authority"))
            return;
        constexpr float DT = 1.0f / 60;
        for (int tick = 0; tick < 30; ++tick) {
            if (!fixture.check(world->update(DT).has_value(), "advance past startup hiding"))
                return;
        }

        auto received = world->handle_incoming_packets(
            {std::make_shared<EntityDestroyPacket>(REPLICA_ID, ByteArray{}, true)});
        if (!fixture.check(received.has_value(), "accept authoritative projectile death packet"))
            return;
        for (int tick = 0; tick < 30 && world->entity(REPLICA_ID); ++tick) {
            if (!fixture.check(world->update(DT).has_value(),
                               "advance interpolation until replica retirement"))
                return;
        }
        auto masterFailed = world->remove_entity(masterId, true);
        ASSERT_FALSE(masterFailed);
        ASSERT_TRUE(masterFailed.error().diagnostic_summary()->entity);
        EXPECT_EQ(masterFailed.error().diagnostic_summary()->entity->id, masterId);
        EXPECT_EQ(masterFailed.error().diagnostic_summary()->entity->stage, "destroy");
        if (!fixture.check(!masterFailed && world->entity(masterId) == *master,
                           "master failure stays attached") ||
            !fixture.check(!world->entity(REPLICA_ID) && replica->in_world(),
                           "authoritative slave removal detaches its remaining presentation work"))
            return;
        WorldRenderData display;
        auto count = [&](String const& marker) {
            return std::ranges::count(display.particles, marker, &Particle::string);
        };
        if (!fixture
                 .check(world->render(display, 0, std::nullopt, PresentationContext()).has_value(),
                        "render failure prefix") ||
            !fixture.check(count("master-prefix") == 1 && count("replica-prefix") == 1 &&
                               count("master-tail") == 0 && count("replica-tail") == 0,
                           "client publishes both accepted prefixes without a premature tail"))
            return;
        if (!fixture.check(write_projectile_action(projectile_dispatch_particle("repaired-middle"),
                                                   repairFile)
                               .has_value(),
                           "repair client death action"))
            return;
        ASSERT_TRUE(root.hot_reload());
        auto masterReaped = world->remove_entity(masterId, true);
        if (!fixture.check(masterReaped.has_value(), masterReaped ? "finish client master removal"
                                                                  : masterReaped.error().what()) ||
            !fixture.check(world->update(DT).has_value(),
                           "finish detached replica work next tick") ||
            !fixture
                 .check(world->render(display, 0, std::nullopt, PresentationContext()).has_value(),
                        "render acknowledged suffixes"))
            return;
        fixture.check(!world->entity(masterId) && !replica->in_world(),
                      "both projectiles finish removal");
        fixture.check(count("master-prefix") == 1 && count("replica-prefix") == 1 &&
                          count("repaired-middle") == 2 && count("master-tail") == 1 &&
                          count("replica-tail") == 1,
                      "WorldClient commits each successful particle exactly once across removal "
                      "retries");
    });

const GameTestRegistration CLIENT_SNAPSHOTS_RETAIN_PRESENCE_ACROSS_CAMERA_TRANSITIONS(
    "WorldSnapshot", "ClientSnapshotsRetainPresenceAcrossCameraTransitions", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        world->set_spawning_enabled(false);
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::High));
        ASSERT_TRUE(world->generate_region(RectI(896, 896, 1728, 1152)));
        auto database = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto parameters = Json::parse(R"({
    "timeToLive":3600,"power":0,"onlyHitTerrain":true,
    "scripts":[],"periodicActions":[],"actionOnCollide":[],
    "actionOnReap":[],"actionOnHit":[],"actionOnTimeout":[],
    "movementSettings":{"collisionEnabled":false,"gravityEnabled":false}
  })");
        ASSERT_TRUE(parameters) << parameters.error().what();
        auto anchor = (*database)->create_projectile("grenade", *parameters);
        ASSERT_TRUE(anchor) << anchor.error().what();
        (*anchor)->set_initial_position(Vec2F(1000, 1000));
        (*anchor)->set_initial_velocity(Vec2F());
        ASSERT_TRUE(world->add_entity(*anchor));
        auto target = (*database)->create_projectile("grenade", *parameters);
        ASSERT_TRUE(target) << target.error().what();
        (*target)->set_initial_position(Vec2F(1100, 1000));
        (*target)->set_initial_velocity(Vec2F());
        ASSERT_TRUE(world->add_entity(*target));
        auto factory = root.content().get<EntityFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        std::array<std::shared_ptr<WorldClientState>, 2> states;
        for (unsigned i = 0; i < states.size(); ++i) {
            auto state = WorldClientState::create(root);
            ASSERT_TRUE(state) << state.error().what();
            states[i] = *state;
            NetCompatibilityRules rules(i ? LEGACY_VERSION : OPEN_PROTOCOL_VERSION);
            states[i]->set_net_compatibility_rules(rules);
            states[i]->set_client_presence_entities({(*anchor)->entity_id()});
            auto added =
                world->add_client(MIN_CLIENT_CONNECTION_ID + i,
                                  SpawnTargetPosition(Vec2F(1024, 1024)), true, false, rules);
            ASSERT_TRUE(added) << added.error().what();
            ASSERT_TRUE(*added);
            ASSERT_TRUE(
                world->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID + i,
                                               {std::make_shared<WorldStartAcknowledgePacket>()}));
        }
        std::array<HashMap<EntityId, std::shared_ptr<Entity>>, 2> visible;
        std::array<HashMap<Vec2I, NetTile>, 2> clientTiles;
        struct RetainedSnapshot {
            std::shared_ptr<TileArrayUpdatePacket> packet;
            ByteArray wire;
            NetCompatibilityRules rules;
        };
        std::vector<RetainedSnapshot> retainedSnapshots;
        for (unsigned phase = 0; phase < 3; ++phase) {
            HashMap<Vec2I, std::shared_ptr<TileArrayUpdatePacket>> sharedSectors;
            for (unsigned i = 0; i < states.size(); ++i) {
                // The presence region remains near the anchor while the camera crosses
                // sectors. Re-entering must create the target again, not reuse a delta
                // version retained from the old visibility set.
                states[i]->set_window(phase == 1 ? RectI(1472, 960, 1664, 1088)
                                                 : RectI(960, 960, 1152, 1088));
                auto delta = states[i]->write_delta();
                ASSERT_TRUE(delta) << delta.error().what();
                ASSERT_TRUE(
                    world->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID + i,
                                                   {std::make_shared<WorldClientStateUpdatePacket>(
                                                       *delta)}));
            }
            ASSERT_TRUE(
                world->set_liquid(Vec2I(1100, 1004), LiquidId(1), 0.5f + phase * 0.1f, 0.5f));
            ASSERT_TRUE(world->update(1.0f / 60.0f));
            for (unsigned i = 0; i < states.size(); ++i) {
                NetCompatibilityRules rules(i ? LEGACY_VERSION : OPEN_PROTOCOL_VERSION);
                auto packets = world->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID + i);
                ASSERT_TRUE(packets) << packets.error().what();
                bool updateSetSeen = false;
                bool stepSeen = false;
                bool targetCreated = false;
                bool targetDestroyed = false;
                for (auto const& original : *packets) {
                    DataStreamBuffer wire;
                    wire.set_stream_compatibility_version(rules);
                    ASSERT_TRUE(original->write(wire));
                    auto decoded = create_packet(original->type());
                    ASSERT_TRUE(decoded) << decoded.error().what();
                    ASSERT_TRUE(wire.seek(0));
                    ASSERT_TRUE((*decoded)->read(wire));
                    auto atEnd = wire.at_end();
                    ASSERT_TRUE(atEnd);
                    EXPECT_TRUE(*atEnd);
                    DataStreamBuffer encodedAgain;
                    encodedAgain.set_stream_compatibility_version(rules);
                    ASSERT_TRUE((*decoded)->write(encodedAgain));
                    if (auto expected = as<WorldStartPacket>(original)) {
                        auto actual = as<WorldStartPacket>(*decoded);
                        ASSERT_TRUE(actual);
                        EXPECT_EQ(std::tie(expected->templateData, expected->skyData,
                                           expected->weatherData, expected->playerStart,
                                           expected->playerRespawn, expected->respawnInWorld,
                                           expected->worldProperties, expected->dungeonIdGravity,
                                           expected->dungeonIdBreathable,
                                           expected->protectedDungeonIds, expected->clientId,
                                           expected->localInterpolationMode),
                                  std::tie(actual->templateData, actual->skyData,
                                           actual->weatherData, actual->playerStart,
                                           actual->playerRespawn, actual->respawnInWorld,
                                           actual->worldProperties, actual->dungeonIdGravity,
                                           actual->dungeonIdBreathable, actual->protectedDungeonIds,
                                           actual->clientId, actual->localInterpolationMode));
                    } else if (auto expected = as<CentralStructureUpdatePacket>(original)) {
                        auto actual = as<CentralStructureUpdatePacket>(*decoded);
                        ASSERT_TRUE(actual);
                        EXPECT_EQ(expected->structureData, actual->structureData);
                    } else if (auto expected = as<WorldLayoutUpdatePacket>(original)) {
                        auto actual = as<WorldLayoutUpdatePacket>(*decoded);
                        ASSERT_TRUE(actual);
                        EXPECT_EQ(expected->layoutData, actual->layoutData);
                    } else if (auto expected = as<EntityUpdateSetPacket>(original)) {
                        auto actual = as<EntityUpdateSetPacket>(*decoded);
                        ASSERT_TRUE(actual);
                        EXPECT_EQ(expected->forConnection, actual->forConnection);
                        EXPECT_EQ(expected->deltas, actual->deltas);
                    } else {
                        EXPECT_EQ(wire.data(), encodedAgain.data());
                    }
                    auto const& packet = *decoded;
                    if (packet->type() == PacketType::StepUpdate)
                        stepSeen = true;
                    if (auto array = as<TileArrayUpdatePacket>(packet)) {
                        auto source = as<TileArrayUpdatePacket>(original);
                        ASSERT_TRUE(source);
                        auto [shared, first] = sharedSectors.insert(source->min, source);
                        if (!first)
                            EXPECT_EQ(source, shared->second);
                        retainedSnapshots.push_back({source, wire.data(), rules});
                        for (std::size_t x = 0; x < array->array.extent(0); ++x) {
                            for (std::size_t y = 0; y < array->array.extent(1); ++y) {
                                auto pos = array->min + Vec2I(x, y);
                                auto server = world->get_server_tile(pos);
                                ASSERT_TRUE(server) << server.error().what();
                                auto const& tile = server->get();
                                NetTile expected;
                                expected.foreground = tile.foreground;
                                expected.foregroundHueShift = tile.foregroundHueShift;
                                expected.foregroundColorVariant = tile.foregroundColorVariant;
                                expected.foregroundMod = tile.foregroundMod;
                                expected.foregroundModHueShift = tile.foregroundModHueShift;
                                expected.background = tile.background;
                                expected.backgroundHueShift = tile.backgroundHueShift;
                                expected.backgroundColorVariant = tile.backgroundColorVariant;
                                expected.backgroundMod = tile.backgroundMod;
                                expected.backgroundModHueShift = tile.backgroundModHueShift;
                                expected.liquid = tile.liquid.net_update();
                                expected.collision = tile.get_collision();
                                expected.blockBiomeIndex = tile.blockBiomeIndex;
                                expected.environmentBiomeIndex = tile.environmentBiomeIndex;
                                expected.dungeonId = tile.dungeonId;
                                DataStreamBuffer expectedWire;
                                expectedWire.set_stream_compatibility_version(rules);
                                ASSERT_TRUE(expectedWire.write(expected));
                                DataStreamBuffer actualWire;
                                actualWire.set_stream_compatibility_version(rules);
                                ASSERT_TRUE(actualWire.write(array->array(x, y)));
                                EXPECT_EQ(expectedWire.data(), actualWire.data());
                                clientTiles[i].set(pos, array->array(x, y));
                            }
                        }
                    } else if (auto tile = as<TileUpdatePacket>(packet)) {
                        EXPECT_TRUE(clientTiles[i].contains(tile->position));
                        clientTiles[i].set(tile->position, tile->tile);
                    } else if (auto liquid = as<TileLiquidUpdatePacket>(packet)) {
                        auto tile = clientTiles[i].get(liquid->position);
                        ASSERT_TRUE(tile) << tile.error().what();
                        tile->get().liquid = liquid->liquidUpdate;
                    }
                    if (auto entityCreate = as<EntityCreatePacket>(packet)) {
                        EXPECT_TRUE(stepSeen);
                        EXPECT_FALSE(updateSetSeen);
                        EXPECT_FALSE(visible[i].contains(entityCreate->entityId));
                        auto entity = (*factory)->net_load_entity(entityCreate->entityType,
                                                                  entityCreate->storeData, rules);
                        ASSERT_TRUE(entity) << entity.error().what();
                        ASSERT_TRUE(
                            (*entity)->read_net_state(entityCreate->firstNetState, 0.0f, rules));
                        visible[i][entityCreate->entityId] = *entity;
                        targetCreated |= entityCreate->entityId == (*target)->entity_id();
                    } else if (auto entityDestroy = as<EntityDestroyPacket>(packet)) {
                        EXPECT_TRUE(visible[i].remove(entityDestroy->entityId));
                        EXPECT_FALSE(entityDestroy->death);
                        targetDestroyed |= entityDestroy->entityId == (*target)->entity_id();
                    } else if (auto update = as<EntityUpdateSetPacket>(packet)) {
                        updateSetSeen = true;
                        for (auto const& [id, delta] : update->deltas) {
                            auto entity = visible[i].get(id);
                            ASSERT_TRUE(entity) << entity.error().what();
                            ASSERT_TRUE(entity->get()->read_net_state(delta, 0.0f, rules));
                        }
                    }
                }
                EXPECT_TRUE(stepSeen);
                EXPECT_TRUE(visible[i].contains((*anchor)->entity_id()));
                EXPECT_EQ(visible[i].contains((*target)->entity_id()), phase != 1);
                EXPECT_EQ(targetCreated, phase != 1);
                EXPECT_EQ(targetDestroyed, phase == 1);
                if (phase != 1) {
                    auto installed = clientTiles[i].get(Vec2I(1100, 1004));
                    ASSERT_TRUE(installed) << installed.error().what();
                    auto live = world->get_server_tile(Vec2I(1100, 1004));
                    ASSERT_TRUE(live) << live.error().what();
                    auto expected = live->get().liquid.net_update();
                    EXPECT_EQ(installed->get().liquid.liquid, expected.liquid);
                    EXPECT_EQ(installed->get().liquid.level, expected.level);
                }
            }
            // Later world changes and snapshots must not mutate packets already
            // handed to an asynchronous consumer, including the other wire version.
            for (auto const& retained : retainedSnapshots) {
                DataStreamBuffer wire;
                wire.set_stream_compatibility_version(retained.rules);
                ASSERT_TRUE(retained.packet->write(wire));
                EXPECT_EQ(wire.data(), retained.wire);
            }
        }
    });

const GameTestRegistration NESTED_NPC_RETIREMENT(
    "WorldSnapshot", "NestedDeathsPublishDropsOnceBeforeDetachAndKeepReplacement",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(write_test_assets(overlay, {{"retirement.treasurepools", R"({
                "retirementLoot":[[0,{"fill":[{"item":"dirtmaterial"}],"poolRounds":0}]]
            })"},
                                                {"retirement.lua", R"(
                -- Tool eligibility also asks shouldDie before the world queues
                -- removal. Record the transition, not the number of polls.
                local decided = false
                function shouldDie()
                  if not decided then
                    decided = true
                    world.setProperty("deathDecision", entity.id())
                  end
                  return true
                end
                function die() world.setProperty("dying", entity.id()) end
                function uninit() world.setProperty("detached", entity.id()) end
            )"}}));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        std::vector<EntityId> decisions, deaths;
        unsigned detached = 0;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        world.set_spawning_enabled(false);
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        Vec2F const center{1024, 1024};
        auto joined = world.add_client(CLIENT, SpawnTargetPosition(center), true);
        ASSERT_TRUE(joined && *joined);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT,
                                          {std::make_shared<WorldStartAcknowledgePacket>()}));
        auto npcs = (*root)->content().get<NpcDatabase>();
        auto shots = (*root)->content().get<ProjectileDatabase>();
        ASSERT_TRUE(npcs && shots);
        auto replacement =
            (*shots)->create_projectile("grenade", JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(replacement);
        (*replacement)->set_initial_position(center);
        (*replacement)->set_initial_velocity({});
        for (EntityId id : {4001, 4002}) {
            auto variant =
                (*npcs)->generate_npc_variant("human", "villager", 1.f, id, JsonObject{});
            ASSERT_TRUE(variant) << variant.error().what();
            variant->scripts = {"/retirement.lua"};
            variant->dropPools = {"retirementLoot"};
            auto npc = (*npcs)->create_npc(std::move(*variant));
            ASSERT_TRUE(npc) << npc.error().what();
            (*npc)->set_position(center);
            ASSERT_TRUE(world.add_entity(*npc, id));
        }
        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, CLIENT, center));
        ASSERT_TRUE(world.get_outgoing_packets(CLIENT));

        auto drops = [&] {
            return std::ranges::count_if(world.entity_ids(), [&](EntityId id) {
                return world.entity(id)->entity_type() == EntityType::ItemDrop;
            });
        };
        world.set_property_listener("deathDecision",
                                    [&](Json const& value) -> std::expected<void, StarException> {
                                        decisions.push_back(value.as<EntityId>().value());
                                        return {};
                                    });
        world.set_property_listener("detached",
                                    [&, drops](
                                        Json const& value) -> std::expected<void, StarException> {
                                        EXPECT_FALSE(world.entity(value.as<EntityId>().value()));
                                        ++detached;
                                        EXPECT_EQ(drops(), detached);
                                        return {};
                                    });
        world.set_property_listener("dying",
                                    [&](Json const& value) -> std::expected<void, StarException> {
                                        auto id = value.as<EntityId>().value();
                                        deaths.push_back(id);
                                        EXPECT_TRUE(world.entity(id));
                                        EXPECT_EQ(drops(), 0);
                                        if (deaths.size() != 1 || decisions.size() != 2)
                                            return {};
                                        // Both decisions are pending. Recursive self-removal must not
                                        // unbind the NPC while its Lua die and native treasure are running.
                                        if (auto nested = world.remove_entity(id, true); !nested)
                                            return nested;
                                        EXPECT_TRUE(world.entity(id));
                                        auto other = decisions.back();
                                        if (auto nested = world.remove_entity(other, true); !nested)
                                            return nested;
                                        EXPECT_FALSE(world.entity(other));
                                        EXPECT_EQ(drops(), 1);
                                        return world.add_entity(*replacement, other);
                                    });
        auto tick = world.update(1.f / 60);
        ASSERT_TRUE(tick) << tick.error().what();
        ASSERT_EQ(decisions.size(), 2u);
        EXPECT_EQ(deaths, decisions);
        auto first = decisions.front(), second = decisions.back();
        EXPECT_FALSE(world.entity(first));
        EXPECT_EQ(world.entity(second), *replacement);
        EXPECT_EQ(drops(), 2);

        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, CLIENT, center));
        auto packets = world.get_outgoing_packets(CLIENT);
        ASSERT_TRUE(packets) << packets.error().what();
        std::vector<std::pair<String, EntityId>> order;
        for (auto const& packet : *packets) {
            if (auto changed = as<UpdateWorldPropertiesPacket>(packet)) {
                for (auto const& [name, value] : changed->updatedProperties)
                    if (name == "dying" || name == "detached")
                        order.emplace_back(name, value.as<EntityId>().value());
            } else if (auto removed = as<EntityDestroyPacket>(packet)) {
                EXPECT_TRUE(removed->death);
                order.emplace_back("destroy", removed->entityId);
            } else if (auto added = as<EntityCreatePacket>(packet);
                       added && added->entityId == second) {
                EXPECT_EQ(added->entityType, EntityType::Projectile);
                order.emplace_back("replacement", second);
            }
        }
        EXPECT_EQ(order, (std::vector<std::pair<String, EntityId>>{{"dying", first},
                                                                   {"dying", second},
                                                                   {"destroy", second},
                                                                   {"detached", second},
                                                                   {"destroy", first},
                                                                   {"detached", first},
                                                                   {"replacement", second}}));
    });

const GameTestRegistration ACTOR_REPLICA_PRESENTATION(
    "WorldSnapshot", "ActorReplicasAnimateBetweenDecisionsAndDiskReloadResumesLua",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(write_test_assets(overlay, {{"actor-decision.lua", R"LUA(
            function init()
              storage.loads = (storage.loads or 0) + 1
            end
            function update()
              storage.step = (storage.step or 0) + 1
              local flying = storage.step == 2
              mcontroller.controlFace(flying and 1 or -1)
              if flying then mcontroller.controlFly({0, 1}) end
              if npc then
                npc.emote(flying and "Sad" or "Happy")
              else
                animator.setGlobalTag("stance", flying and "soar" or "rest")
                monster.setAnimationParameter("decision", storage.step)
              end
            end
        )LUA"},
                                                {"actor-presentation.lua", R"LUA(
            local frame = 0
            function update()
              frame = frame + 1
              local decision = animationConfig.animationParameter("decision", -1)
              localAnimator.clearLightSources()
              localAnimator.addLightSource({position={decision, frame}, color={255, 0, 0}})
            end
        )LUA"}}));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& server = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(server.close()); });
        server.set_spawning_enabled(false);
        TestClientWorld client(**root);
        auto started = client.start();
        ASSERT_TRUE(started) << started.error().what();
        auto factory = (*root)->content().get<EntityFactory>();
        ASSERT_TRUE(factory) << factory.error().what();

        auto exercise = [&]<typename Actor>(std::shared_ptr<Actor> const& master) {
            constexpr EntityId ID = 4001;
            constexpr float DT = 1.0f / 60;
            master->set_position({64, 64});
            ASSERT_TRUE(server.add_entity(master, ID));
            struct Receiver {
                NetCompatibilityRules rules;
                std::shared_ptr<Actor> actor;
                std::uint64_t version = 0;
            };
            Receiver receivers[]{{NetCompatibilityRules(LEGACY_VERSION), {}},
                                 {NetCompatibilityRules(OPEN_PROTOCOL_VERSION), {}}};
            auto detach = make_scope_exit([&] {
                for (auto& peer : receivers)
                    if (peer.actor && peer.actor->in_world())
                        EXPECT_TRUE(peer.actor->uninit());
            });
            auto checkPose = [](Actor& actor, bool flying) {
                auto face = flying ? Direction::Right : Direction::Left;
                EXPECT_EQ(actor.movement_controller().facing_direction(), face);
                EXPECT_EQ(actor.movement_controller().flying(), flying);
                if constexpr (std::same_as<Actor, Npc>) {
                    auto body = actor.humanoid();
                    ASSERT_TRUE(body) << body.error().what();
                    EXPECT_EQ((*body)->facing_direction(), face);
                    EXPECT_EQ((*body)->emote_state(),
                              flying ? HumanoidEmote::Sad : HumanoidEmote::Happy);
                } else {
                    EXPECT_EQ(actor.animation_global_tag("stance"),
                              String(flying ? "soar" : "rest"));
                }
            };
            auto present = [&](Actor& actor, int step, int frame) {
                auto updated = actor.update(DT, frame);
                ASSERT_TRUE(updated) << updated.error().what();
                ASSERT_NO_FATAL_FAILURE(checkPose(actor, step == 2));
                if constexpr (std::same_as<Actor, Monster>) {
                    struct Lights : NullRenderCallback {
                        std::expected<void, StarException>
                        add_light_source(LightSource light) override {
                            positions.push_back(light.position);
                            return {};
                        }
                        List<Vec2F> positions;
                    } lights;
                    ASSERT_TRUE(actor.render_light_sources(lights));
                    EXPECT_TRUE(std::ranges::contains(lights.positions, Vec2F(step, frame)));
                }
                auto disk = actor.disk_store();
                ASSERT_TRUE(disk) << disk.error().what();
                EXPECT_EQ(disk->get("scriptStorage"), Json(JsonObject{}));
            };
            for (int step : {1, 2}) {
                SCOPED_TRACE(step);
                auto updated = server.update(DT);
                ASSERT_TRUE(updated) << updated.error().what();
                ASSERT_NO_FATAL_FAILURE(checkPose(*master, step == 2));
                for (auto& peer : receivers) {
                    SCOPED_TRACE(peer.rules.version());
                    if (step == 1) {
                        auto store = master->net_store(peer.rules);
                        ASSERT_TRUE(store) << store.error().what();
                        auto entity =
                            (*factory)->net_load_entity(master->entity_type(), *store, peer.rules);
                        ASSERT_TRUE(entity) << entity.error().what();
                        peer.actor = as<Actor>(*entity);
                        ASSERT_TRUE(peer.actor);
                        ASSERT_TRUE(peer.actor->init(*client.world(), ID, EntityMode::Slave));
                    } else {
                        // The server has already decided to fly, but the delta hasn't arrived.
                        ASSERT_NO_FATAL_FAILURE(present(*peer.actor, 1, 2));
                    }
                    auto state = master->write_net_state(peer.version, peer.rules);
                    ASSERT_TRUE(state) << state.error().what();
                    ASSERT_FALSE(state->first.empty());
                    EXPECT_EQ(state->first.span().front(), static_cast<char>(step == 1));
                    peer.version = state->second;
                    auto read = peer.actor->read_net_state(state->first, 0, peer.rules);
                    ASSERT_TRUE(read) << read.error().what();
                    ASSERT_NO_FATAL_FAILURE(present(*peer.actor, step, step == 1 ? 1 : 3));
                }
            }

            // Reuse the id while the old owner still exists. Facing and script storage
            // survive the save; the active flight command belongs to the retired actor.
            auto saved = master->disk_store();
            ASSERT_TRUE(saved) << saved.error().what();
            EXPECT_EQ(saved->get("scriptStorage"), Json(JsonObject{{"step", 2}, {"loads", 1}}));
            ASSERT_TRUE(server.remove_entity(ID, false));
            auto loaded = (*factory)->disk_load_entity(master->entity_type(), *saved);
            ASSERT_TRUE(loaded) << loaded.error().what();
            auto resumed = as<Actor>(*loaded);
            ASSERT_TRUE(resumed);
            ASSERT_TRUE(server.add_entity(resumed, ID));
            EXPECT_EQ(resumed->movement_controller().facing_direction(), Direction::Right);
            EXPECT_FALSE(resumed->movement_controller().flying());
            ASSERT_TRUE(server.update(DT));
            ASSERT_NO_FATAL_FAILURE(checkPose(*resumed, false));
            auto after = resumed->disk_store();
            ASSERT_TRUE(after) << after.error().what();
            EXPECT_EQ(after->get("scriptStorage"), Json(JsonObject{{"step", 3}, {"loads", 2}}));
            ASSERT_TRUE(server.remove_entity(ID, false));
        };

        JsonObject parameters{{"scripts", JsonArray{"/actor-decision.lua"}},
                              {"initialScriptDelta", 1}};
        auto npcs = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(npcs);
        auto human = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, parameters);
        ASSERT_TRUE(human) << human.error().what();
        auto npc = (*npcs)->create_npc(std::move(*human));
        ASSERT_TRUE(npc) << npc.error().what();
        ASSERT_NO_FATAL_FAILURE(exercise(*npc));

        parameters.set("animationScripts", JsonArray{"/actor-presentation.lua"});
        auto monsters = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(monsters);
        auto poptop = (*monsters)->monster_variant("poptop", 1234, parameters);
        ASSERT_TRUE(poptop) << poptop.error().what();
        auto monster = (*monsters)->create_monster(std::move(*poptop), 1);
        ASSERT_TRUE(monster) << monster.error().what();
        ASSERT_NO_FATAL_FAILURE(exercise(*monster));
    });

const GameTestRegistration MIXED_PROTOCOL_STATUS_ANIMATORS(
    "WorldSnapshot", "MixedProtocolsPartitionStatusAnimatorCreatesAndDeltas",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(write_test_assets(
            overlay,
            {{"snapshot.animation", R"({"lights":{"lamp":{}}})"},
             {"snapshot-back.statuseffect",
              R"({"name":"snapshot-back","animationConfig":"/snapshot.animation","includeBack":true})"},
             {"snapshot-front.statuseffect",
              R"({"name":"snapshot-front","animationConfig":"/snapshot.animation","includeBack":false})"}}));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        Vec2F const center(1024, 1024);
        constexpr ConnectionId A = MIN_CLIENT_CONNECTION_ID;
        std::initializer_list<ConnectionId> const observers{A, A + 1, A + 2, A + 3, A + 4, A + 5};
        constexpr std::array PROTOCOLS{NetCompatibilityRules(18u),
                                       NetCompatibilityRules(19u),
                                       NetCompatibilityRules(20u),
                                       NetCompatibilityRules(21u),
                                       NetCompatibilityRules(21u).with_status_effect_names(true),
                                       NetCompatibilityRules(21u).with_sub_world_retirement(true)};
        for (auto id : observers) {
            auto joined =
                world.add_client(id, SpawnTargetPosition(center), true, false, PROTOCOLS[id - A]);
            ASSERT_TRUE(joined && *joined);
            ASSERT_TRUE(
                world.handle_incoming_packets(id,
                                              {std::make_shared<WorldStartAcknowledgePacket>()}));
            ASSERT_TRUE(world.get_outgoing_packets(id));
        }

        auto npcs = (*root)->content().get<NpcDatabase>();
        auto factory = (*root)->content().get<EntityFactory>();
        ASSERT_TRUE(npcs && factory);
        auto variant = (*npcs)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject{});
        ASSERT_TRUE(variant) << variant.error().what();
        auto npc = (*npcs)->create_npc(std::move(*variant));
        ASSERT_TRUE(npc) << npc.error().what();
        (*npc)->set_position(center);
        ASSERT_TRUE(world.add_entity(*npc));
        auto const entityId = (*npc)->entity_id();
        auto& status = (*npc)->status_controller();
        String const config = "/snapshot.animation";
        auto animator = NetworkedAnimator::create(**root, config);
        ASSERT_TRUE(animator) << animator.error().what();
        std::array<std::shared_ptr<Npc>, PROTOCOLS.size()> replicas;
        auto publish = [&](String const& effect, bool full, bool includeBack) {
            SCOPED_TRACE(effect.utf8());
            ASSERT_TRUE(status.add_ephemeral_effect({effect, 60}));
            auto count = status.active_unique_status_effect_summary().size();
            auto sent = WorldServerTestAccess::snapshot_region(world, observers, center);
            ASSERT_TRUE(sent) << sent.error().what();
            std::array<std::shared_ptr<Packet>, PROTOCOLS.size()> deliveries;
            for (auto id : observers) {
                SCOPED_TRACE(id);
                std::size_t const i = id - A;
                auto rules = PROTOCOLS[i];
                auto packets = world.get_outgoing_packets(id);
                ASSERT_TRUE(packets) << packets.error().what();
                std::optional<std::reference_wrapper<ByteArray const>> state;
                for (auto const& packet : *packets) {
                    if (auto create = as<EntityCreatePacket>(packet);
                        create && create->entityId == entityId) {
                        ASSERT_TRUE(full);
                        auto entity = (*factory)->net_load_entity(create->entityType,
                                                                  create->storeData, rules);
                        ASSERT_TRUE(entity) << entity.error().what();
                        replicas[i] = as<Npc>(*entity);
                        state = std::cref(create->firstNetState);
                    } else if (auto update = as<EntityUpdateSetPacket>(packet)) {
                        auto delta = update->deltas.find_ref(entityId);
                        if (!delta)
                            continue;
                        ASSERT_FALSE(full);
                        state = std::cref(delta->get());
                    } else {
                        continue;
                    }
                    ASSERT_FALSE(deliveries[i]);
                    deliveries[i] = packet;
                }
                ASSERT_TRUE(state && replicas[i]);
                for (std::size_t j = 0; j < i; ++j) {
                    // Retirement is universe-only. Status names change the entity wire.
                    bool compatible = rules.version() == PROTOCOLS[j].version() &&
                                      rules.supports_status_effect_names() ==
                                          PROTOCOLS[j].supports_status_effect_names();
                    EXPECT_EQ(deliveries[i] == deliveries[j], compatible);
                }

                // Both a full group and an incremental Add frame each child separately.
                // Build that frame independently of the status codec, including its length.
                DataStreamBuffer child;
                child.set_stream_compatibility_version(rules);
                ASSERT_TRUE(child.write(std::optional<String>(config)));
                if (rules.version() >= 19)
                    ASSERT_TRUE(child.write(includeBack));
                ASSERT_TRUE((*animator)->net_store(child, rules));
                DataStreamBuffer frame;
                ASSERT_TRUE(frame.write(child.data()));
                auto const& bytes = state->get();
                ASSERT_FALSE(bytes.empty());
                EXPECT_EQ(bytes.span().front(), static_cast<char>(full));
                EXPECT_FALSE(std::ranges::search(bytes.span(), frame.span()).empty());
                auto loaded = replicas[i]->read_net_state(bytes, 0, rules);
                ASSERT_TRUE(loaded) << loaded.error().what();
                auto& received = replicas[i]->status_controller();
                EXPECT_EQ(received.active_unique_status_effect_summary().size(), count);
                EXPECT_EQ(received.unique_status_effect_active(effect),
                          rules.supports_status_effect_names());
            }
        };
        ASSERT_NO_FATAL_FAILURE(publish("snapshot-back", true, true));
        ASSERT_NO_FATAL_FAILURE(publish("snapshot-front", false, false));
    });

const GameTestRegistration WINDOW_SUBSCRIPTIONS(
    "WorldSnapshot", "OverlappingWindowsKeepIndependentCursorsAndFinalDeltas",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr ConnectionId A = MIN_CLIENT_CONNECTION_ID, B = A + 1, C = A + 2, D = A + 3;
        auto protocol = [](ConnectionId id) {
            return NetCompatibilityRules(id == D ? LEGACY_VERSION : OPEN_PROTOCOL_VERSION)
                .with_sub_world_retirement(id == B);
        };
        for (auto id : {A, B, C, D}) {
            auto joined = world.add_client(id, SpawnTargetPosition(Vec2F(1024, 1024)), true, false,
                                           protocol(id));
            ASSERT_TRUE(joined && *joined);
            ASSERT_TRUE(
                world.handle_incoming_packets(id,
                                              {std::make_shared<WorldStartAcknowledgePacket>()}));
            ASSERT_TRUE(world.get_outgoing_packets(id));
        }
        auto database = root.content().get<ProjectileDatabase>();
        auto factory = root.content().get<EntityFactory>();
        ASSERT_TRUE(database && factory);
        auto make = [&](float x) {
            auto shot = (*database)
                            ->create_projectile("grenade", JsonObject{{"scripts", JsonArray{}}})
                            .value();
            shot->set_initial_position({x, 1024});
            shot->set_initial_velocity({});
            return shot;
        };
        auto shot = make(1);
        constexpr EntityId ID = 4242;
        ASSERT_TRUE(world.add_entity(shot, ID));
        auto const& map = WorldServerTestAccess::entity_map(world);
        List<RectI> windows{{-10, 1016, 6, 1032}, {0, 1016, 20, 1032}};
        auto publish = [&](std::initializer_list<ConnectionId> observers) {
            return WorldServerTestAccess::snapshot_regions(world, observers, windows);
        };
        std::array<std::shared_ptr<Projectile>, 4> replicas;
        auto consume = [&](ConnectionId observer, unsigned creates, unsigned deltas,
                           unsigned exits) {
            SCOPED_TRACE(observer);
            auto packets = world.get_outgoing_packets(observer);
            ASSERT_TRUE(packets);
            auto& replica = replicas[observer - A];
            auto rules = protocol(observer);
            unsigned created = 0, updated = 0, departed = 0;
            for (auto const& packet : *packets) {
                if (auto first = as<EntityCreatePacket>(packet); first && first->entityId == ID) {
                    ASSERT_FALSE(replica);
                    auto entity =
                        (*factory)->net_load_entity(first->entityType, first->storeData, rules);
                    ASSERT_TRUE(entity);
                    replica = as<Projectile>(*entity);
                    ASSERT_TRUE(replica);
                    ASSERT_TRUE(replica->read_net_state(first->firstNetState, 0, rules));
                    ++created;
                } else if (auto update = as<EntityUpdateSetPacket>(packet)) {
                    if (auto delta = update->deltas.find_ref(ID)) {
                        ASSERT_TRUE(replica);
                        ASSERT_TRUE(replica->read_net_state(delta->get(), 0, rules));
                        ++updated;
                    }
                } else if (auto exit = as<EntityDestroyPacket>(packet);
                           exit && exit->entityId == ID) {
                    ASSERT_TRUE(replica);
                    EXPECT_TRUE(exit->finalNetState.empty());
                    EXPECT_FALSE(exit->death);
                    replica.reset();
                    ++departed;
                }
            }
            EXPECT_EQ(created, creates);
            EXPECT_EQ(updated, deltas);
            EXPECT_EQ(departed, exits);
            if (replica) {
                EXPECT_EQ(replica->position(), shot->position());
                EXPECT_EQ(replica->velocity(), shot->velocity());
            }
        };
        ASSERT_TRUE(publish({A, B, C, D}));
        for (auto id : {A, B, C, D})
            ASSERT_NO_FATAL_FAILURE(consume(id, 1, 0, 0));

        // No geometry change. C and D deliberately keep the first cursor.
        shot->movement_controller().set_velocity({4, 0});
        ASSERT_TRUE(publish({A, B}));
        for (auto id : {A, B})
            ASSERT_NO_FATAL_FAILURE(consume(id, 0, 1, 0));
        for (float x : {15.f, 2047.f, 40.f, 1.f}) {
            shot->movement_controller().set_position({x, 1024});
            ASSERT_TRUE(map->update_by_type({}));
            ASSERT_TRUE(publish({A, B}));
            for (auto id : {A, B})
                ASSERT_NO_FATAL_FAILURE(consume(id, x == 1, x == 15 || x == 2047, x == 40));
        }
        shot->movement_controller().set_velocity({8, 0});
        ASSERT_TRUE(world.remove_entity(ID, false));
        std::array<std::shared_ptr<EntityDestroyPacket>, 4> finals;
        for (auto id : {A, B, C, D}) {
            auto packets = world.get_outgoing_packets(id);
            ASSERT_TRUE(packets);
            auto& final = finals[id - A];
            for (auto const& packet : *packets)
                if (auto exit = as<EntityDestroyPacket>(packet); exit && exit->entityId == ID) {
                    ASSERT_FALSE(final);
                    final = std::move(exit);
                }
            ASSERT_TRUE(final);
            auto& replica = replicas[id - A];
            ASSERT_TRUE(replica->read_net_state(final->finalNetState, 0, protocol(id)));
            EXPECT_EQ(replica->velocity(), Vec2F(8, 0));
            EXPECT_EQ(replica->position(), Vec2F(1, 1024));
            replica.reset();
        }
        EXPECT_EQ(finals[0], finals[1]);
        EXPECT_NE(finals[0], finals[2]);
        EXPECT_NE(finals[2], finals[3]);
        shot = make(3);
        ASSERT_TRUE(world.add_entity(shot, ID));
        ASSERT_TRUE(publish({A, B, C, D}));
        for (auto id : {A, B, C, D})
            ASSERT_NO_FATAL_FAILURE(consume(id, 1, 0, 0));
        windows.clear();
        for (unsigned pass = 0; pass < 2; ++pass) {
            ASSERT_TRUE(publish({A, B}));
            for (auto id : {A, B})
                ASSERT_NO_FATAL_FAILURE(consume(id, 0, 0, pass == 0));
        }
    });

const GameTestRegistration PARTIAL_WINDOW_REENTRY(
    "WorldSnapshot", "ReentrySplitsSharedDeltasAtMiddleAndTail", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr ConnectionId A = MIN_CLIENT_CONNECTION_ID, B = A + 1, C = A + 2;
        for (auto id : {A, B, C}) {
            auto joined = world.add_client(id, SpawnTargetPosition(Vec2F(1024, 1024)), true);
            ASSERT_TRUE(joined && *joined);
            ASSERT_TRUE(
                world.handle_incoming_packets(id,
                                              {std::make_shared<WorldStartAcknowledgePacket>()}));
            ASSERT_TRUE(world.get_outgoing_packets(id));
        }
        auto database = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        for (int i = 0; i < 3; ++i) {
            auto shot =
                (*database)->create_projectile("grenade", JsonObject{{"scripts", JsonArray{}}});
            ASSERT_TRUE(shot);
            (*shot)->set_initial_position({992.f + 32 * i, 1024});
            (*shot)->set_initial_velocity({});
            ASSERT_TRUE(world.add_entity(*shot));
        }
        List<RectI> const full{{976, 1008, 1072, 1040}};
        ASSERT_TRUE(WorldServerTestAccess::snapshot_regions(world, {A, B, C}, full));
        // Learn the actual wire order rather than relying on pointer hashes.
        std::vector<EntityId> order;
        auto initial = world.get_outgoing_packets(A);
        ASSERT_TRUE(initial);
        for (auto const& packet : *initial)
            if (auto first = as<EntityCreatePacket>(packet))
                order.push_back(first->entityId);
        ASSERT_EQ(order.size(), 3u);
        for (auto observer : {B, C}) {
            ASSERT_TRUE(world.get_outgoing_packets(observer));
            List<RectI> keep;
            for (auto id : order)
                if (id != order[observer - A])
                    keep.push_back(
                        RectI::with_center(Vec2I::floor(world.entity(id)->position()), {16, 16}));
            ASSERT_TRUE(WorldServerTestAccess::snapshot_regions(world, {observer}, keep));
            auto exits = world.get_outgoing_packets(observer);
            ASSERT_TRUE(exits);
            ASSERT_TRUE(std::ranges::any_of(*exits, [&](auto const& packet) {
                auto exit = as<EntityDestroyPacket>(packet);
                return exit && exit->entityId == order[observer - A];
            }));
        }
        for (auto id : order)
            as<Projectile>(world.entity(id))->movement_controller().set_velocity({8, 0});
        ASSERT_TRUE(WorldServerTestAccess::snapshot_regions(world, {A, B, C}, full));
        for (auto observer : {A, B, C}) {
            auto packets = world.get_outgoing_packets(observer);
            ASSERT_TRUE(packets);
            bool created = false, updated = false;
            for (auto const& packet : *packets) {
                if (auto first = as<EntityCreatePacket>(packet)) {
                    EXPECT_FALSE(created || updated);
                    EXPECT_NE(observer, A);
                    EXPECT_EQ(first->entityId, order[observer - A]);
                    created = true;
                } else if (auto delta = as<EntityUpdateSetPacket>(packet)) {
                    EXPECT_FALSE(updated);
                    EXPECT_EQ(created, observer != A);
                    for (auto id : order)
                        EXPECT_EQ(delta->deltas.contains(id),
                                  observer == A || id != order[observer - A]);
                    updated = true;
                }
            }
            EXPECT_TRUE(updated);
        }
    });

const GameTestRegistration LARGE_WINDOW_REPLACEMENT(
    "WorldSnapshot", "LargeWindowsRetireBeforeRecreatingAndKeepObserverOrder",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr ConnectionId A = MIN_CLIENT_CONNECTION_ID, B = A + 1;
        for (auto id : {A, B}) {
            auto joined = world.add_client(id, SpawnTargetPosition(Vec2F(1024, 1024)), true);
            ASSERT_TRUE(joined && *joined);
            ASSERT_TRUE(
                world.handle_incoming_packets(id,
                                              {std::make_shared<WorldStartAcknowledgePacket>()}));
            ASSERT_TRUE(world.get_outgoing_packets(id));
        }
        auto database = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        auto add = [&](EntityId id, float x) {
            auto shot =
                (*database)->create_projectile("grenade", JsonObject{{"scripts", JsonArray{}}});
            ASSERT_TRUE(shot);
            (*shot)->set_initial_position({x, 1024});
            (*shot)->set_initial_velocity({});
            ASSERT_TRUE(world.add_entity(*shot, id));
            ASSERT_EQ((*shot)->entity_id(), id);
        };
        constexpr EntityId CENTER = 4000, LEFT = CENTER + 1024, RIGHT = LEFT + 16;
        for (auto id = CENTER; id < LEFT; ++id)
            ASSERT_NO_FATAL_FAILURE(add(id, 1024));
        for (int i = 0; i < 16; ++i) {
            ASSERT_NO_FATAL_FAILURE(add(LEFT + i, 960));
            ASSERT_NO_FATAL_FAILURE(add(RIGHT + i, 1088));
        }
        RectI const left{944, 1008, 1040, 1040}, right{1008, 1008, 1104, 1040};
        auto publish = [&](List<RectI> const& regions) {
            return WorldServerTestAccess::snapshot_regions(world, {A, B}, regions);
        };
        ASSERT_TRUE(publish({left}));
        for (auto id : {A, B})
            ASSERT_TRUE(world.get_outgoing_packets(id));

        // A prepares a fresh view, B uses the shared result. Both must see the
        // old generation retire before the step, then exits, creates and deltas.
        ASSERT_TRUE(world.remove_entity(CENTER, false));
        ASSERT_NO_FATAL_FAILURE(add(CENTER, 1028));
        auto replacement = as<Projectile>(world.entity(CENTER));
        ASSERT_TRUE(replacement);
        auto transition = [&](List<RectI> const& regions, EntityId leaving, EntityId entering,
                              bool replaced) {
            ASSERT_TRUE(publish(regions));
            std::vector<EntityId> firstExits, firstCreates;
            for (auto observer : {A, B}) {
                auto packets = world.get_outgoing_packets(observer);
                ASSERT_TRUE(packets);
                bool step = false, update = false, retired = false;
                std::vector<EntityId> exits, creates;
                for (auto const& packet : *packets) {
                    if (packet->type() == PacketType::StepUpdate) {
                        EXPECT_EQ(retired, replaced);
                        step = true;
                    } else if (auto exit = as<EntityDestroyPacket>(packet)) {
                        EXPECT_FALSE(update);
                        EXPECT_TRUE(creates.empty());
                        EXPECT_FALSE(exit->death);
                        if (!step) {
                            EXPECT_FALSE(retired);
                            EXPECT_EQ(exit->entityId, CENTER);
                            retired = true;
                        } else {
                            EXPECT_TRUE(exit->finalNetState.empty());
                            exits.push_back(exit->entityId);
                        }
                    } else if (auto create = as<EntityCreatePacket>(packet)) {
                        EXPECT_TRUE(step);
                        EXPECT_FALSE(update);
                        creates.push_back(create->entityId);
                    } else if (auto delta = as<EntityUpdateSetPacket>(packet)) {
                        EXPECT_EQ(delta->deltas.contains(CENTER), !replaced);
                        update = true;
                    }
                }
                EXPECT_TRUE(step && update);
                if (observer == A) {
                    firstExits = exits;
                    firstCreates = creates;
                } else {
                    EXPECT_EQ(exits, firstExits);
                    EXPECT_EQ(creates, firstCreates);
                }
                std::ranges::sort(exits);
                std::ranges::sort(creates);
                ASSERT_EQ(exits.size(), 16u);
                ASSERT_EQ(creates.size(), 16u + replaced);
                if (replaced)
                    EXPECT_EQ(creates.front(), CENTER);
                for (int i = 0; i < 16; ++i) {
                    EXPECT_EQ(exits[i], leaving + i);
                    EXPECT_EQ(creates[i + replaced], entering + i);
                }
            }
        };
        ASSERT_NO_FATAL_FAILURE(transition({right}, LEFT, RIGHT, true));
        replacement->movement_controller().set_velocity({8, 0});
        ASSERT_NO_FATAL_FAILURE(
            transition({left, RectI(1008, 1008, 1056, 1040)}, RIGHT, LEFT, false));
    });

const GameTestRegistration ENTITY_DELTA_SNAPSHOT_ISOLATES_FAILED_CREATE(
    "WorldSnapshot", "EntityDeltaSnapshotIsolatesFailedCreate", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] {
            for (auto connection : world.client_ids()) {
                auto removed = world.remove_client(connection);
                EXPECT_TRUE(removed) << removed.error().what();
            }
            auto closed = world.close();
            EXPECT_TRUE(closed) << closed.error().what();
        });
        world.set_spawning_enabled(false);

        constexpr ConnectionId FIRST = MIN_CLIENT_CONNECTION_ID, FAILING = FIRST + 1;
        constexpr std::array<ConnectionId, 4> CONNECTIONS{FIRST, FAILING, FAILING + 1, FAILING + 2};
        constexpr std::array<ConnectionId, 3> OBSERVERS{FIRST, CONNECTIONS[2], CONNECTIONS[3]};
        auto rulesFor = [&OBSERVERS](ConnectionId connection) {
            return NetCompatibilityRules{}.with_sub_world_retirement(connection ==
                                                                     OBSERVERS.back());
        };
        Vec2I const projectileCenter{1000, 1000}, playerCenter{1400, 1000};
        for (auto const& center : {projectileCenter, playerCenter})
            ASSERT_TRUE(world.generate_region(RectI::with_center(center, {48, 48})));
        for (auto connection : CONNECTIONS) {
            auto const center = connection == FAILING ? playerCenter : projectileCenter;
            auto const window = RectI::with_center(center, {48, 48});
            auto const rules = rulesFor(connection);
            auto added = world.add_client(connection, SpawnTargetPosition(Vec2F(center)), true,
                                          false, rules);
            ASSERT_TRUE(added && *added);
            auto state = WorldClientState::create(root);
            ASSERT_TRUE(state) << state.error().what();
            (*state)->set_net_compatibility_rules(rules);
            (*state)->set_window(window);
            auto delta = (*state)->write_delta();
            ASSERT_TRUE(delta) << delta.error().what();
            ASSERT_TRUE(
                world.handle_incoming_packets(connection,
                                              {std::make_shared<WorldStartAcknowledgePacket>(),
                                               std::make_shared<WorldClientStateUpdatePacket>(
                                                   std::move(*delta))}));
        }

        std::array<RectF, 257> probes;
        for (std::size_t i = 0; i < probes.size(); ++i) {
            float x = i % 3 == 0 ? 1000 : i % 3 == 1 ? 3448 : 400;
            probes[i] = RectF(x, 1000, x + 1, 1001);
        }
        auto flags = world.visible_to_players(probes);
        ASSERT_TRUE(flags) << flags.error().what();
        ASSERT_EQ(flags->size(), probes.size());
        for (std::size_t i = 0; i < probes.size(); ++i) {
            auto single = world.is_visible_to_player(probes[i]);
            ASSERT_TRUE(single);
            EXPECT_EQ((*flags)[i] != 0, *single);
            EXPECT_EQ(*single, i % 3 != 2);
        }

        auto projectiles = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(projectiles) << projectiles.error().what();
        auto projectile =
            (*projectiles)
                ->create_projectile("grenade", JsonObject{{"timeToLive", 3600},
                                                          {"power", 0},
                                                          {"scripts", JsonArray{}},
                                                          {"movementSettings",
                                                           JsonObject{{"collisionEnabled", false},
                                                                      {"gravityEnabled", false}}}});
        ASSERT_TRUE(projectile) << projectile.error().what();
        (*projectile)->set_initial_position(Vec2F(projectileCenter));
        (*projectile)->set_initial_velocity({});
        ASSERT_TRUE(world.add_entity(*projectile));
        EntityId const projectileId = (*projectile)->entity_id();

        auto factory = root.content().get<EntityFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        constexpr float DT = 1.0f / 60.0f;
        ASSERT_TRUE(world.update(DT));
        std::array<std::shared_ptr<Entity>, OBSERVERS.size()> replicas;
        std::shared_ptr<EntityCreatePacket> sharedCreate;
        for (std::size_t i = 0; i < OBSERVERS.size(); ++i) {
            auto packets = world.get_outgoing_packets(OBSERVERS[i]);
            ASSERT_TRUE(packets) << packets.error().what();
            auto const rules = rulesFor(OBSERVERS[i]);
            for (auto const& packet : *packets) {
                if (auto create = as<EntityCreatePacket>(packet);
                    create && create->entityId == projectileId) {
                    ASSERT_FALSE(replicas[i]);
                    if (!sharedCreate)
                        sharedCreate = create;
                    EXPECT_EQ(create, sharedCreate);
                    auto replica =
                        (*factory)->net_load_entity(create->entityType, create->storeData, rules);
                    ASSERT_TRUE(replica) << replica.error().what();
                    ASSERT_TRUE((*replica)->read_net_state(create->firstNetState, 0.0f, rules));
                    replicas[i] = std::move(*replica);
                }
            }
            ASSERT_TRUE(replicas[i]);
            EXPECT_EQ(replicas[i]->position(), Vec2F(projectileCenter));
        }

        auto consume = [&](std::size_t i, std::optional<Vec2F> expectedPosition) {
            SCOPED_TRACE(OBSERVERS[i]);
            auto packets = world.get_outgoing_packets(OBSERVERS[i]);
            ASSERT_TRUE(packets) << packets.error().what();
            unsigned updates = 0;
            for (auto const& packet : *packets) {
                if (auto create = as<EntityCreatePacket>(packet))
                    EXPECT_NE(create->entityId, projectileId);
                if (auto update = as<EntityUpdateSetPacket>(packet);
                    update && update->forConnection == SERVER_CONNECTION_ID) {
                    ++updates;
                    auto delta = update->deltas.find_ref(projectileId);
                    ASSERT_EQ(delta.has_value(), expectedPosition.has_value());
                    if (delta) {
                        ASSERT_TRUE(replicas[i]->read_net_state(delta->get(), 0.0f,
                                                                rulesFor(OBSERVERS[i])));
                        EXPECT_EQ(replicas[i]->position(), *expectedPosition);
                    }
                }
            }
            EXPECT_EQ(updates, 1u);
        };
        // A shared create must leave all three observers on the same baseline.
        ASSERT_TRUE(world.update(DT));
        for (std::size_t i = 0; i < OBSERVERS.size(); ++i)
            ASSERT_NO_FATAL_FAILURE(consume(i, std::nullopt));
        ASSERT_TRUE(world.get_outgoing_packets(FAILING));
        auto settled = (*projectile)->snapshot_net_state();
        ASSERT_TRUE(settled) << settled.error().what();

        auto players = root.content().get<PlayerFactory>();
        ASSERT_TRUE(players) << players.error().what();
        auto donor = (*players)->create();
        ASSERT_TRUE(donor) << donor.error().what();
        ASSERT_TRUE((*donor)->finalize_creation());
        ASSERT_TRUE((*donor)->move_to(Vec2F(playerCenter)));
        auto playerStore = (*donor)->net_store(rulesFor(FIRST));
        auto playerState = (*donor)->write_net_state(0, rulesFor(FIRST));
        auto playerSpace = connection_entity_space(FIRST);
        ASSERT_TRUE(playerStore && playerState && playerSpace);
        ASSERT_TRUE(
            world.handle_incoming_packets(FIRST,
                                          {std::make_shared<
                                              EntityCreatePacket>(EntityType::Player,
                                                                  std::move(*playerStore),
                                                                  std::move(playerState->first),
                                                                  playerSpace->first)}));
        auto player = as<Player>(world.entity(playerSpace->first));
        ASSERT_TRUE(player && player->unique_id());
        auto identity = player->unique_id();
        struct PlayerIdentityAccess : Entity {
            static void assign(Entity& entity, std::optional<String> id) {
                std::invoke(&PlayerIdentityAccess::set_unique_id, entity, std::move(id));
            }
        };
        PlayerIdentityAccess::assign(*player, std::nullopt);
        auto const failedPosition = Vec2F(projectileCenter) + Vec2F(4, 0);
        (*projectile)->set_initial_position(failedPosition);
        auto isolated = world.update(DT);
        PlayerIdentityAccess::assign(*player, std::move(identity));
        ASSERT_TRUE(isolated) << isolated.error().what();
        for (std::size_t i = 0; i < OBSERVERS.size(); ++i)
            ASSERT_NO_FATAL_FAILURE(consume(i, failedPosition));
        auto afterFailure = (*projectile)->snapshot_net_state();
        ASSERT_TRUE(afterFailure) << afterFailure.error().what();
        EXPECT_EQ(afterFailure->second, settled->second + 1);

        auto const nextPosition = Vec2F(projectileCenter) + Vec2F(12, 0);
        (*projectile)->set_initial_position(nextPosition);
        ASSERT_TRUE(world.update(DT));
        for (std::size_t i = 0; i < OBSERVERS.size(); ++i)
            ASSERT_NO_FATAL_FAILURE(consume(i, nextPosition));
        auto retried = (*projectile)->snapshot_net_state();
        ASSERT_TRUE(retried) << retried.error().what();
        // All observers advanced together despite the rejected player.
        EXPECT_EQ(retried->second, afterFailure->second + 1);
    });

const GameTestRegistration EMPTY_DELTA_REFRESHES_MOVING_PRESENCE_SECTORS(
    "WorldSnapshot", "EmptyDeltaRefreshesMovingPresenceSectors", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        world->set_spawning_enabled(false);
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::High));

        auto const sectorSize = Vec2I::filled(WORLD_SECTOR_SIZE);
        auto const originSector = RectI::with_size(Vec2I(1024, 1024), sectorSize);
        auto const destinationSector = RectI::with_size(Vec2I(1536, 1024), sectorSize);
        auto const markerOffset = sectorSize / 2;
        auto const marker = destinationSector.min() + markerOffset;
        constexpr DungeonId MARKER_DUNGEON_ID = 23;
        ASSERT_TRUE(world->generate_region(originSector.padded(WORLD_SECTOR_SIZE)));
        ASSERT_TRUE(world->generate_region(destinationSector.padded(WORLD_SECTOR_SIZE)));
        ASSERT_TRUE(
            world->set_dungeon_id(RectI::with_size(marker, Vec2I(1, 1)), MARKER_DUNGEON_ID));

        auto database = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto parameters = Json::parse(R"({
    "timeToLive":3600,"power":0,"onlyHitTerrain":true,
    "scripts":[],"periodicActions":[],"actionOnCollide":[],
    "actionOnReap":[],"actionOnHit":[],"actionOnTimeout":[],
    "movementSettings":{"collisionEnabled":false,"gravityEnabled":false}
  })");
        ASSERT_TRUE(parameters) << parameters.error().what();
        auto anchor = (*database)->create_projectile("grenade", *parameters);
        ASSERT_TRUE(anchor) << anchor.error().what();
        (*anchor)->set_initial_position(Vec2F(originSector.min() + markerOffset));
        (*anchor)->set_initial_velocity(Vec2F());
        ASSERT_TRUE(world->add_entity(*anchor));
        auto const anchorId = (*anchor)->entity_id();

        std::array const rules{NetCompatibilityRules(OPEN_PROTOCOL_VERSION),
                               NetCompatibilityRules(LEGACY_VERSION)};
        std::array<std::shared_ptr<WorldClientState>, rules.size()> states;
        auto sendState = [&](unsigned client, bool expectEmpty) {
            SCOPED_TRACE(rules[client].version());
            auto delta = states[client]->write_delta();
            ASSERT_TRUE(delta) << delta.error().what();
            ASSERT_EQ(delta->empty(), expectEmpty);

            DataStreamBuffer wire;
            wire.set_stream_compatibility_version(rules[client]);
            ASSERT_TRUE(WorldClientStateUpdatePacket(std::move(*delta)).write(wire));
            ASSERT_TRUE(wire.seek(0));
            auto decoded = std::make_shared<WorldClientStateUpdatePacket>();
            ASSERT_TRUE(decoded->read(wire));
            ASSERT_EQ(decoded->worldClientStateDelta.empty(), expectEmpty);
            ASSERT_TRUE(world->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID + client,
                                                       {std::move(decoded)}));
        };
        auto checkSnapshots = [&](bool expectOrigin, bool expectDestination) {
            for (unsigned client = 0; client < rules.size(); ++client) {
                SCOPED_TRACE(rules[client].version());
                auto packets = world->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID + client);
                ASSERT_TRUE(packets) << packets.error().what();
                bool originSeen = false;
                bool destinationSeen = false;
                for (auto const& packet : *packets) {
                    auto snapshot = as<TileArrayUpdatePacket>(packet);
                    if (!snapshot)
                        continue;
                    originSeen |= snapshot->min == originSector.min();
                    if (snapshot->min != destinationSector.min())
                        continue;

                    DataStreamBuffer wire;
                    wire.set_stream_compatibility_version(rules[client]);
                    ASSERT_TRUE(snapshot->write(wire));
                    ASSERT_TRUE(wire.seek(0));
                    TileArrayUpdatePacket decoded;
                    ASSERT_TRUE(decoded.read(wire));
                    ASSERT_EQ(decoded.min, destinationSector.min());
                    ASSERT_EQ(decoded.array.extent(0), WORLD_SECTOR_SIZE);
                    ASSERT_EQ(decoded.array.extent(1), WORLD_SECTOR_SIZE);
                    EXPECT_EQ(decoded.array(markerOffset[0], markerOffset[1]).dungeonId,
                              MARKER_DUNGEON_ID);
                    destinationSeen = true;
                }
                EXPECT_EQ(originSeen, expectOrigin);
                EXPECT_EQ(destinationSeen, expectDestination);
            }
        };

        RectI const window(488, 1000, 536, 1048);
        for (unsigned client = 0; client < rules.size(); ++client) {
            auto state = WorldClientState::create(root);
            ASSERT_TRUE(state) << state.error().what();
            states[client] = std::move(*state);
            states[client]->set_net_compatibility_rules(rules[client]);
            states[client]->set_window(window);
            states[client]->set_client_presence_entities({anchorId});
            auto added = world->add_client(MIN_CLIENT_CONNECTION_ID + client,
                                           SpawnTargetPosition(Vec2F(window.center())), true, false,
                                           rules[client]);
            ASSERT_TRUE(added) << added.error().what();
            ASSERT_TRUE(*added);
            ASSERT_TRUE(
                world->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID + client,
                                               {std::make_shared<WorldStartAcknowledgePacket>()}));
            ASSERT_NO_FATAL_FAILURE(sendState(client, false));
        }
        constexpr float DT = 1.0f / 60.0f;
        ASSERT_TRUE(world->update(DT));
        ASSERT_NO_FATAL_FAILURE(checkSnapshots(true, false));

        // Moving the same entity can activate its new location, but it cannot
        // deliver the sector until the server recomputes the client's active set.
        auto const destination = Vec2F(marker);
        (*anchor)->set_initial_position(destination);
        ASSERT_TRUE(world->update(DT));
        ASSERT_EQ(world->entity(anchorId), *anchor);
        ASSERT_EQ((*anchor)->position(), destination);
        auto active = world->region_active(destinationSector);
        ASSERT_TRUE(active) << active.error().what();
        ASSERT_TRUE(*active);
        ASSERT_NO_FATAL_FAILURE(checkSnapshots(false, false));

        for (unsigned client = 0; client < rules.size(); ++client)
            ASSERT_NO_FATAL_FAILURE(sendState(client, true));
        ASSERT_TRUE(world->update(DT));
        ASSERT_NO_FATAL_FAILURE(checkSnapshots(false, true));
    });

const GameTestRegistration ENTITY_UPDATE_SET_BORROWS_PACKET(
    "WorldSnapshot", "EntityUpdateSetBorrowsSharedPacketAndForwardsEmptyUpdate",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        // The observer only consumes replica packets. Use the test server's own
        // WorldStart instead of logging a separate player into a ship world.
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto universe = UniverseClient::create(root, {}, {}, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto created = WorldClient::create(root, MIN_CLIENT_SUB_WORLD_ID, **universe);
        ASSERT_TRUE(created) << created.error().what();
        auto const& client = *created;
        auto closeClient = make_scope_exit([&] { EXPECT_TRUE(client->close()); });
        constexpr ConnectionId OBSERVER = MIN_CLIENT_CONNECTION_ID;
        ConnectionId const owner = OBSERVER + 1;
        NetCompatibilityRules const rules;

        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(storage.has_value(), "create ephemeral server storage"))
            return;
        auto server = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        if (!fixture.check(server.has_value(),
                           server ? "create world server" : server.error().what()))
            return;
        auto closeServer = make_scope_exit(
            [&] { fixture.check((*server)->close().has_value(), "close world server"); });
        (*server)->set_spawning_enabled(false);
        for (auto connection : {owner, OBSERVER}) {
            auto added = (*server)->add_client(connection, SpawnTargetPosition(Vec2F(1024, 1024)),
                                               true, false, rules);
            ASSERT_TRUE(added && *added);
            if (connection == OBSERVER) {
                auto packets = (*server)->get_outgoing_packets(OBSERVER);
                ASSERT_TRUE(packets && !packets->empty());
                ASSERT_TRUE(as<WorldStartPacket>(packets->front()));
                ASSERT_TRUE(client->handle_incoming_packets(*packets));
                ASSERT_TRUE(client->in_world());
                ASSERT_EQ(client->connection(), OBSERVER);
                auto replies = client->get_outgoing_packets();
                ASSERT_TRUE(std::ranges::any_of(replies, [](auto const& packet) {
                    return is<WorldStartAcknowledgePacket>(packet);
                }));
                ASSERT_TRUE((*server)->handle_incoming_packets(OBSERVER, replies));
            } else {
                ASSERT_TRUE(
                    (*server)->handle_incoming_packets(owner, {std::make_shared<
                                                                  WorldStartAcknowledgePacket>()}));
            }
        }

        auto database = root.content().get<ProjectileDatabase>();
        if (!fixture.check(database.has_value(), "load projectile database"))
            return;
        auto donor =
            (*database)->create_projectile("grenade", JsonObject{{"timeToLive", 3600},
                                                                 {"scripts", JsonArray{}}});
        if (!fixture.check(donor.has_value(),
                           donor ? "create donor projectile" : donor.error().what()))
            return;
        (*donor)->set_initial_position({20, 20});
        auto store = (*donor)->net_store(rules);
        auto baseline = (*donor)->write_net_state(0, rules);
        if (!fixture.check(store && baseline, "encode projectile store and full state"))
            return;
        auto space = connection_entity_space(owner);
        if (!fixture.check(space.has_value(), "get entity ID range for owner"))
            return;
        auto const hit = space->first;
        auto const miss = hit + 1;
        for (auto id : {hit, miss}) {
            auto create = std::make_shared<EntityCreatePacket>(EntityType::Projectile, *store,
                                                               baseline->first, id);
            if (!fixture.check((*server)->handle_incoming_packets(owner, {create}).has_value(),
                               "server accepts entity create") ||
                !fixture.check(client->handle_incoming_packets({create}).has_value(),
                               "client accepts shared entity create"))
                return;
            for (auto const& entity : {(*server)->entity(id), client->entity(id)}) {
                if (!fixture.check(entity && entity->is_slave(),
                                   "create publishes a slave projectile") ||
                    !fixture.check(entity->disable_interpolation().has_value(),
                                   "disable automatic interpolation for this replica"))
                    return;
                fixture.check(std::abs(entity->position()[0] - 20.0f) < 0.01f,
                              "full state initializes replica position");
            }
        }

        (*donor)->set_initial_position({24, 20});
        auto delta = (*donor)->write_net_state(baseline->second, rules);
        if (!fixture.check(delta && !delta->first.empty(), "encode projectile movement delta"))
            return;
        // Give both omitted replicas a future sample. A blank delta at either
        // world's current lead time retimes that sample rather than skipping it.
        for (auto const& entity : {(*server)->entity(miss), client->entity(miss)}) {
            if (!fixture.check(entity->enable_interpolation(0.0f).has_value(),
                               "enable interpolation on omitted replica") ||
                !fixture.check(entity->read_net_state(delta->first, 1000.0f, rules).has_value(),
                               "queue a future sample") ||
                !fixture.check(std::abs(entity->position()[0] - 20.0f) < 0.01f,
                               "future sample is not yet visible"))
                return;
        }
        auto shared = std::make_shared<EntityUpdateSetPacket>(owner);
        shared->deltas[hit] = delta->first;
        if (!fixture.check((*server)->handle_incoming_packets(owner, {shared}).has_value(),
                           "server applies owner deltas") ||
            !fixture.check(client->handle_incoming_packets({shared}).has_value(),
                           "client applies the same packet"))
            return;
        auto retained = shared->deltas.find_ref(hit);
        fixture.check(retained && retained->get() == delta->first,
                      "shared packet retains its exact delta bytes");
        for (auto const& entity : {(*server)->entity(hit), client->entity(hit)})
            fixture.check(std::abs(entity->position()[0] - 24.0f) < 0.01f,
                          "replica with a delta applies the new position");
        for (auto const& entity : {(*server)->entity(miss), client->entity(miss)})
            fixture.check(std::abs(entity->position()[0] - 24.0f) < 0.01f,
                          "omitted replica gets a blank delta and retimes its future sample");

        // Drain the prior relay so the next tick can only forward the blank set.
        if (!fixture.check((*server)->update(1.0f / 60.0f).has_value(),
                           "tick server after applying a delta") ||
            !fixture.check((*server)->get_outgoing_packets(OBSERVER).has_value(),
                           "drain initial relay"))
            return;
        auto blank = std::make_shared<EntityUpdateSetPacket>(owner);
        if (!fixture.check((*server)->handle_incoming_packets(owner, {blank}).has_value(),
                           "server accepts empty update set") ||
            !fixture.check((*server)->update(1.0f / 60.0f).has_value(),
                           "tick server to forward empty update set"))
            return;
        auto forwarded = (*server)->get_outgoing_packets(OBSERVER);
        if (!fixture.check(forwarded.has_value(), "collect forwarded packets"))
            return;
        unsigned forwards = 0;
        for (auto const& packet : *forwarded) {
            if (auto update = as<EntityUpdateSetPacket>(packet);
                update && update->forConnection == owner) {
                ++forwards;
                fixture.check(update->deltas.empty(), "forwarded update set is empty");
                fixture.check(client->handle_incoming_packets({update}).has_value(),
                              "client accepts forwarded blank update");
            }
        }
        fixture.check(forwards == 1u, "relay forwards exactly one owner update set");
        if (!fixture.check((*server)->update(1.0f / 60.0f).has_value(),
                           "tick without a new owner update"))
            return;
        auto idle = (*server)->get_outgoing_packets(OBSERVER);
        if (!fixture.check(idle.has_value(), "collect idle outgoing packets"))
            return;
        fixture.check(std::ranges::none_of(*idle,
                                           [owner](auto const& packet) {
                                               auto update = as<EntityUpdateSetPacket>(packet);
                                               return update && update->forConnection == owner;
                                           }),
                      "idle tick does not forward the previous blank update again");
    });

const GameTestRegistration WORLD_REPLAY_MATCHES_REAL_SERVER(
    "WorldReplay", "RecordReplayMatchesRealServerWithMutationsAndPackets", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.mixRandomEntropy = false;
        auto isolated = Root::create(std::move(settings));
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        root.random().seed(0x5245504c4159ull);
        root.presentation_random().seed(0x50524553ull);
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });

        auto sectors = WorldReplayAccess::loaded_sectors(*world);
        ASSERT_FALSE(sectors.empty());
        auto const& sector = sectors.front();
        Vec2I center(static_cast<int>(sector.first * WORLD_SECTOR_SIZE + WORLD_SECTOR_SIZE / 2),
                     static_cast<int>(sector.second * WORLD_SECTOR_SIZE + WORLD_SECTOR_SIZE / 2));
        ASSERT_TRUE(world->set_property("replayMutation", Json(7)));

        auto attached = WorldReplayRecorder::attach(*world);
        ASSERT_TRUE(attached) << attached.error().what();
        auto& recorder = *attached;
        recorder.set_spawning_enabled(false);
        ASSERT_TRUE(world->set_liquid(center, LiquidId(1), 0.5f, 0.25f));
        auto external = recorder.capture_external();
        ASSERT_TRUE(external) << external.error().what();
        auto fidelity = recorder.set_fidelity(WorldServerFidelity::High);
        ASSERT_TRUE(fidelity) << fidelity.error().what();
        auto added =
            recorder.add_client(MIN_CLIENT_CONNECTION_ID, SpawnTargetPosition(Vec2F(center)), true,
                                false, NetCompatibilityRules{});
        ASSERT_TRUE(added) << added.error().what();
        ASSERT_TRUE(*added);
        ASSERT_TRUE(
            recorder.handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                             {std::make_shared<WorldStartAcknowledgePacket>()}));
        for (unsigned tick = 0; tick < 4; ++tick) {
            auto updated = recorder.update(1.0f / 60.0f);
            ASSERT_TRUE(updated) << updated.error().what();
            auto outgoing = recorder.get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
            ASSERT_TRUE(outgoing) << outgoing.error().what();
        }
        auto removed = recorder.remove_client(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(removed) << removed.error().what();
        auto finished = std::move(recorder).finish();
        ASSERT_TRUE(finished) << finished.error().what();
        ASSERT_TRUE(world->close());
        ASSERT_EQ(finished->steps().size(), 4u);
        ASSERT_EQ(finished->event_count(), 14u);

        auto path = File::relative_to(*directory, "session.replay");
        ASSERT_TRUE(finished->save(path));
        auto loaded = WorldReplayRecording::load(path);
        ASSERT_TRUE(loaded) << loaded.error().what();

        root.random().seed(98273);
        root.presentation_random().seed(87234);
        auto gameplay = root.random().capture_state();
        auto presentation = root.presentation_random().capture_state();
        auto replay = WorldReplayPlayer::create(root, *loaded);
        ASSERT_TRUE(replay) << replay.error().what();
        auto player = std::move(*replay);
        replay->close();
        auto result = player.run();
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_TRUE(result->matched) << result->diagnostic.utf8();
        EXPECT_EQ(result->stepsReplayed, 4u);
        EXPECT_EQ(result->stepsExpected, 4u);
        EXPECT_FALSE(result->field);
        EXPECT_EQ(result->stepsReplayed, player.world()->current_step());
        player.close();
        EXPECT_EQ(root.random().capture_state(), gameplay);
        EXPECT_EQ(root.presentation_random().capture_state(), presentation);
    });

const GameTestRegistration WORLD_REPLAY_DIVERGENCE_AND_MALFORMED(
    "WorldReplay", "ReportsFirstDifferingFieldAndRejectsMalformedRecordings",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        auto attached = WorldReplayRecorder::attach(*world);
        ASSERT_TRUE(attached) << attached.error().what();
        auto& recorder = *attached;
        recorder.set_spawning_enabled(false);
        ASSERT_TRUE(recorder.update(1.0f / 60.0f));
        auto finished = std::move(recorder).finish();
        ASSERT_TRUE(finished) << finished.error().what();
        ASSERT_TRUE(world->close());
        auto recording = *finished;
        ASSERT_EQ(recording.steps().size(), 1u);
        auto& step = recording.steps().front();
        ASSERT_FALSE(step.phases.empty());
        auto& phase = step.phases.front();
        auto& fields = phase.fields;
        auto target = std::find_if(fields.begin(), fields.end(),
                                   [](auto const& field) { return field.path == String("world"); });
        ASSERT_NE(target, fields.end());
        auto const originalFieldDigest = target->digest;
        target->digest ^= 0x1234u;
        phase.digest ^= 1u;

        auto divergent = WorldReplayPlayer::create(root, recording);
        ASSERT_TRUE(divergent) << divergent.error().what();
        auto result = (*divergent).run();
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_FALSE(result->matched);
        ASSERT_TRUE(result->tick);
        EXPECT_EQ(*result->tick, step.step);
        ASSERT_TRUE(result->phase);
        EXPECT_EQ(*result->phase, TickPhase::Timers);
        ASSERT_TRUE(result->field);
        EXPECT_EQ(*result->field, String("world"));
        ASSERT_TRUE(result->expectedDigest);
        ASSERT_TRUE(result->actualDigest);
        EXPECT_EQ(*result->expectedDigest, originalFieldDigest ^ 0x1234u);
        EXPECT_EQ(*result->actualDigest, originalFieldDigest);
        EXPECT_NE(result->diagnostic.utf8().find("world"), std::string::npos);

        auto bytes = recording.serialize();
        auto parse = [](ByteArray const& data) {
            return WorldReplayRecording::parse(
                std::span<char const>(data.span().data(), data.size()));
        };
        EXPECT_TRUE(parse(bytes));
        auto truncated = bytes;
        if (!truncated.empty())
            truncated.remove_suffix(1);
        EXPECT_FALSE(parse(truncated));
        auto trailing = bytes;
        trailing.push_back('\0');
        EXPECT_FALSE(parse(trailing));
        auto badVersion = bytes;
        ASSERT_GT(badVersion.size(), 8u);
        badVersion[8] = 99;
        EXPECT_FALSE(parse(badVersion));
        auto badMagic = bytes;
        ASSERT_GT(badMagic.size(), 0u);
        badMagic[0] = '!';
        EXPECT_FALSE(parse(badMagic));
        EXPECT_FALSE(WorldReplayRecording::parse(std::span<char const>()));
    });
