import star.json;
import star.json_codec;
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
import star.compression;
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

import star.lua;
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
import star.world_services;
import star.world_simulation;
import star.world_scripts;
import star.tile_modification;
import star.world;
import star.celestial_types;
import star.chat_types;
import star.warping;
import star.wiring;
import star.player_types;
import star.player;
import star.player_inventory;
import star.player_log;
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
import star.world_client;
import star.interpolation_tracker;
import star.spawn_type_database;
import star.spawner;
import star.simulation_boundary;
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
import star.universe_client;
import star.command_processor;
import star.message_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;
import star.particle_database;
import star.content_runtime;
import star.game_test;
import star.test_universe;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.falling_blocks_agent;
import star.material_types;
import star.material_database;
import star.liquids_database;
import star.world_generation;
import star.item;
import star.inventory_types;
import star.item_database;
import star.material_item;
import star.item_drop;
import star.rect;
import star.object;
import star.object_database;
import star.format;
import star.game_timers;
import star.time;

#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

using namespace Star;

namespace Star {

struct WorldServerTestAccess {
    using Timing = WorldServer::UpdateTiming;
    using Limit = WorldServer::ProcessingLimit;

    static List<Vec2I> damage_order(WorldServer const& world) {
        return world.damagedBlocks_.values();
    }

    static std::expected<void, StarException> recover_blocks(WorldServer& world, float dt) {
        auto binding = world.root().content().pin();
        return world.update_damaged_blocks_(binding.snapshot(), dt);
    }

    static std::expected<void, StarException>
    snapshot_region(WorldServer& world, std::initializer_list<ConnectionId> observers,
                    Vec2F position) {
        WorldServer::WorldReplication::Batch batch;
        List<RectI> const regions{RectI::with_center(Vec2I::floor(position), {16, 16})};
        auto content = world.root().content().capture();
        for (auto observer : observers) {
            if (auto queued =
                    world.replication_.queue_update(world, content, observer, true, regions, batch);
                !queued)
                return queued;
        }
        return {};
    }

    static std::expected<void, StarException>
    snapshot_region(WorldServer& world, ConnectionId observer, Vec2F position) {
        return snapshot_region(world, std::initializer_list{observer}, position);
    }

    static auto withhold_snapshot_tiles(WorldServer& world, ConnectionId observer, Vec2I position) {
        auto& tiles = *world.worldState_.tiles;
        auto const sector = tiles.sector_for(position);
        world.replication_.clients.get(observer).value().get()->pendingSectors.add(sector);
        return make_scope_exit([&tiles, sector, block = tiles.unload_sector(sector)]() mutable {
            tiles.load_sector(sector, std::move(block));
        });
    }

    static auto limit_entity_ids(WorldServer& world, EntityId first, EntityId last) {
        auto original =
            std::exchange(world.worldState_.entities,
                          std::make_shared<EntityMap>(world.geometry().size(), first, last));
        return make_scope_exit([&world, original = std::move(original)]() mutable {
            world.worldState_.entities = std::move(original);
        });
    }

    static void start_break_clock(WorldServer& world) {
        world.worldState_.reset_clock(world.current_step(), 120);
        world.tileEntityBreakCheckTimer_ = GameTimer(0.125f);
    }

    static void set_configuration(WorldServer& world, Json settings) {
        auto updated = world.serverConfig_.set("fidelitySettings", std::move(settings));
        ASSERT_TRUE(updated) << updated.error().what();
        world.serverConfig_ = std::move(*updated);
    }

    static std::expected<std::optional<unsigned>, StarException>
    schedule(WorldServer& world, Timing timing, std::uint64_t step) {
        world.worldState_.reset_clock(step, world.worldState_.elapsed());
        return world.should_run_this_step_(timing);
    }

    static std::expected<std::optional<std::uint64_t>, StarException> limit(WorldServer& world,
                                                                            Limit limit) {
        return world.processing_limit_(limit);
    }

    static WorldStorage& world_storage(WorldServer& world) {
        return *world.persistence_.storage;
    }

    static std::expected<void, StarException> generate_queued_sectors(WorldServer& world) {
        return world.persistence_.storage->generate_queue({});
    }

    static std::expected<void, StarException> unload_sectors(WorldServer& world) {
        return world.persistence_.storage->unload_all(true);
    }

    static WorldStructure& central_structure(WorldServer& world) {
        return world.metadata_.centralStructure;
    }

    static void install_join_script(WorldServer& world,
                                    std::shared_ptr<WorldServer::ScriptComponent> script) {
        world.scripts_.contexts.set("joinProbe", std::move(script));
    }
};

}  // namespace Star

namespace {
std::expected<std::shared_ptr<WorldServer>, StarException> create_scheduling_world(Root& root) {
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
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

class PacketQueueProbe : public Entity {
public:
    explicit PacketQueueProbe(Root& root) : Entity(root) {}

    EntityType entity_type() const override {
        return EntityType::Stagehand;
    }
    Vec2F position() const override {
        return {1024, 1024};
    }
    RectF meta_bound_box() const override {
        return RectF::with_size({}, {1, 1});
    }
    MessageResponseResult receive_message(ConnectionId, String const& message,
                                          JsonArray const&) override {
        if (message == "gate") {
            entered.release();
            if (!resume.try_acquire_for(std::chrono::seconds(5)))
                return std::unexpected(StarException("packet queue gate was not released"));
            return std::optional<ChainableJsonMessageResponse>(Json("resumed"));
        }
        if (message == "fail")
            return std::unexpected(StarException("packet queue probe failed"));
        return {};
    }

    std::binary_semaphore entered{0};
    std::counting_semaphore<2> resume{0};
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
    return Plant::create(root,
                         JsonObject{{"tilePosition", json_from_vec2i(origin)},
                                    {"ceiling", ceiling},
                                    {"descriptions", JsonObject{{"description", "Felling probe"}}},
                                    {"ephemeral", false},
                                    {"stemDropConfig", JsonObject{}},
                                    {"foliageDropConfig", JsonObject{}},
                                    {"saplingDropConfig", Json()},
                                    {"tileDamageParameters",
                                     JsonObject{{"damageFactors", JsonObject{{"plantish", 1}}},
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

TEST(TileEditWire, ReplacementKeepsPlacementTagAndVersionedDamageFlag) {
    constexpr std::array<char, 25> BYTES{
        1, 0,    0,      0,    2, 0, 0, 0, 3,  // One edit at (2, 3).
        1, 4,    0x12,   0x34, 1, 0,  // Material, foreground block override, explicit zero hue.
        3, 0x3f, '\x80', 0,    0, 0, 0, 0, 5, 1  // Beamish, amount, harvest, v7 applyDamage.
    };
    PlaceMaterial material{TileLayer::Foreground, 0x1234, MaterialHue{0},
                           TileCollisionOverride::Block};
    ReplaceTileListPacket packet({{{2, 3}, material}}, {TileDamageType::Beamish, 1.0f, 5}, true);
    ReplaceTileListPacket decoded;
    for (unsigned version : {7, 6, 4}) {
        SCOPED_TRACE(version);
        auto bytes = std::span(BYTES).first(version >= 7 ? BYTES.size() : BYTES.size() - 1);
        DataStreamBuffer out;
        out.set_stream_compatibility_version(version);
        ASSERT_TRUE(packet.write(out));
        EXPECT_TRUE(std::ranges::equal(out.span(), bytes));
        DataStreamExternalBuffer in(bytes);
        in.set_stream_compatibility_version(version);
        ASSERT_TRUE(decoded.read(in));
        ASSERT_EQ(in.remaining(), 0u);
        ASSERT_EQ(decoded.modifications.size(), 1u);
        auto placed = std::get_if<PlaceMaterial>(&decoded.modifications.front().second);
        ASSERT_TRUE(placed);
        EXPECT_EQ(placed->layer, TileLayer::Foreground);
        EXPECT_EQ(placed->collisionOverride, TileCollisionOverride::Block);
        EXPECT_EQ(placed->materialHueShift, MaterialHue{0});
        EXPECT_EQ(decoded.applyDamage, version >= 7);
    }
}

const GameTestRegistration WORLD_CLIENT_STATE_ATOMIC_FULL(
    "WorldClientState", "FailedFullReadLeavesStateIntactAndCanRetry", [](GameTest& fixture) {
        auto previous = WorldClientState::create(fixture.root());
        auto replacement = WorldClientState::create(fixture.root());
        auto receiver = WorldClientState::create(fixture.root());
        ASSERT_TRUE(previous);
        ASSERT_TRUE(replacement);
        ASSERT_TRUE(receiver);
        for (auto const& state : {*previous, *replacement, *receiver})
            state->set_net_compatibility_rules({LEGACY_VERSION});

        (*previous)->set_window(RectI::with_size({5, 7}, {11, 13}));
        (*previous)->set_player(31);
        (*previous)->set_client_presence_entities({37, 41});
        auto baseline = (*previous)->write_delta();
        ASSERT_TRUE(baseline);
        ASSERT_TRUE((*receiver)->read_delta(*baseline));

        auto setReplacement = [](WorldClientState& state) {
            state.set_window(RectI::with_size({17, 19}, {23, 29}));
            state.set_player(43);
            state.set_client_presence_entities({47, 53});
        };
        setReplacement(**replacement);
        auto full = (*replacement)->write_delta();
        ASSERT_TRUE(full && !full->empty());
        // Drop the last byte of the last presence ID, after decoding all scalar fields.
        auto truncated = ByteArray(full->span().first(full->size() - 1));
        ASSERT_FALSE((*receiver)->read_delta(truncated));
        auto preserved = (*receiver)->write_delta();
        ASSERT_TRUE(preserved);
        EXPECT_EQ(*preserved, *baseline);

        ASSERT_TRUE((*receiver)->read_delta(*full));
        setReplacement(**previous);
        auto expectedDelta = (*previous)->write_delta();
        auto forwarded = (*receiver)->write_delta();
        ASSERT_TRUE(expectedDelta && !expectedDelta->empty());
        ASSERT_TRUE(forwarded);
        EXPECT_EQ(*forwarded, *expectedDelta);
    });

const GameTestRegistration WORLD_CLIENT_STATE_ATOMIC_DELTA(
    "WorldClientState", "FailedDeltaReadLeavesStateIntactAndCanRetry", [](GameTest& fixture) {
        auto sender = WorldClientState::create(fixture.root());
        auto receiver = WorldClientState::create(fixture.root());
        ASSERT_TRUE(sender);
        ASSERT_TRUE(receiver);

        auto const initialWindow = RectI::with_size({5, 7}, {11, 13});
        (*sender)->set_window(initialWindow);
        (*sender)->set_player(31);
        (*sender)->set_client_presence_entities({37, 41});
        auto baseline = (*sender)->write_delta();
        ASSERT_TRUE(baseline);
        ASSERT_TRUE((*receiver)->read_delta(*baseline));
        auto initialPublication = (*receiver)->write_delta();
        ASSERT_TRUE(initialPublication);
        EXPECT_EQ(*initialPublication, *baseline);

        auto const nextWindow = RectI::with_size({5, 7}, {23, 29});
        (*sender)->set_window(nextWindow);
        (*sender)->set_player(43);
        (*sender)->set_client_presence_entities({47, 53});
        auto delta = (*sender)->write_delta();
        ASSERT_TRUE(delta && !delta->empty());
        // Drop only the group terminator: every changed field's payload is valid.
        auto truncated = ByteArray(delta->span().first(delta->size() - 1));
        ASSERT_FALSE((*receiver)->read_delta(truncated));
        EXPECT_EQ((*receiver)->window(), initialWindow);
        EXPECT_EQ((*receiver)->player_id(), 31);
        auto preserved = (*receiver)->write_delta();
        ASSERT_TRUE(preserved);
        EXPECT_TRUE(preserved->empty());

        ASSERT_TRUE((*receiver)->read_delta(*delta));
        EXPECT_EQ((*receiver)->window(), nextWindow);
        EXPECT_EQ((*receiver)->player_id(), 43);
        auto forwarded = (*receiver)->write_delta();
        ASSERT_TRUE(forwarded);
        EXPECT_EQ(*forwarded, *delta);
    });

const GameTestRegistration WORLD_CENTRAL_STRUCTURE(
    "WorldServerStructure", "InstallsBitmapLayersAndPreservesActiveShipWithoutSpawn",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto image = Image::filled({5, 3}, {0, 0, 0, 255});
        ASSERT_TRUE(image.fill_rect({0, 0}, {5, 1}, Vec4B{13, 17, 19, 255}));
        ASSERT_TRUE(image.set_rgb({4, 2}, Vec4B{23, 29, 31, 255}));
        ASSERT_TRUE(image.set_rgb({0, 1}, Vec4B{37, 41, 43, 255}));
        ASSERT_TRUE(image.set_rgb({4, 1}, Vec4B{37, 41, 43, 255}));
        ASSERT_TRUE(image.set_rgb({2, 1}, Vec4B{47, 53, 59, 255}));
        Buffer png;
        ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
        ASSERT_TRUE(File::write_file(png.take_data(),
                                     File::relative_to(overlay, "central-structure-probe.png")));
        constexpr std::string_view CONFIG = R"JSON({
            "blockImage": "central-structure-probe.png",
            "blocksPosition": [10, 20],
            "config": {"shipUpgrades": {"maxFuel": 73}},
            "blockKey": [
                {"value": [13, 17, 19], "foregroundBlock": true, "backgroundBlock": true,
                 "foregroundMat": "dirt", "foregroundMod": "grass",
                 "foregroundMatHue": 17, "foregroundMatColor": 2,
                 "backgroundMat": "cobblestone", "backgroundMod": "copper",
                 "backgroundMatHue": 91, "backgroundMatColor": 3},
                {"value": [23, 29, 31], "anchor": true},
                {"value": [37, 41, 43], "flags": ["playerSpawn"]},
                {"value": [47, 53, 59], "object": "woodenchair"}
            ]
        })JSON";
        ASSERT_TRUE(
            File::write_file(std::span(CONFIG.data(), CONFIG.size()),
                             File::relative_to(overlay, "central-structure-probe.structure")));

        auto root = plant_test_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto structure = WorldStructure::create(**root, "/central-structure-probe.structure");
        ASSERT_TRUE(structure) << structure.error().what();
        auto materials = (*root)->content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto cobblestone = (*materials)->material_id("cobblestone");
        auto grass = (*materials)->mod_id("grass");
        auto copper = (*materials)->mod_id("copper");
        ASSERT_TRUE(dirt && cobblestone && grass && copper);

        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] {
            for (auto client : world.client_ids())
                EXPECT_TRUE(world.remove_client(client));
            EXPECT_TRUE(world.close());
        });
        constexpr ConnectionId FIRST = MIN_CLIENT_CONNECTION_ID;
        constexpr ConnectionId SECOND = FIRST + 1;
        constexpr ConnectionId NEW_CLIENT = SECOND + 1;
        for (auto observer : {FIRST, SECOND}) {
            auto joined = world.add_client(observer, SpawnTargetPosition(Vec2F(1024, 1024)), true);
            ASSERT_TRUE(joined && *joined);
            ASSERT_TRUE(world.get_outgoing_packets(observer));
        }

        auto installed = world.set_central_structure(std::move(*structure));
        ASSERT_TRUE(installed) << installed.error().what();
        auto expected = world.central_structure().store();
        ASSERT_TRUE(expected) << expected.error().what();
        auto first = world.get_outgoing_packets(FIRST);
        auto second = world.get_outgoing_packets(SECOND);
        ASSERT_TRUE(first && second);
        ASSERT_EQ(first->size(), 1u);
        ASSERT_EQ(second->size(), 1u);
        auto firstUpdate = as<CentralStructureUpdatePacket>(first->front());
        auto secondUpdate = as<CentralStructureUpdatePacket>(second->front());
        ASSERT_TRUE(firstUpdate && secondUpdate);
        EXPECT_NE(firstUpdate, secondUpdate);
        EXPECT_EQ(firstUpdate->structureData, *expected);
        EXPECT_EQ(secondUpdate->structureData, *expected);

        Vec2I const blockPosition{1021, 1022};
        Vec2I const chairPosition{1022, 1023};
        auto expectTile = [&]() {
            auto tile = world.get_server_tile(blockPosition);
            ASSERT_TRUE(tile) << tile.error().what();
            EXPECT_EQ(tile->get().foreground, *dirt);
            EXPECT_EQ(tile->get().foregroundHueShift, MaterialHue{17});
            EXPECT_EQ(tile->get().foregroundColorVariant, MaterialColorVariant{2});
            EXPECT_EQ(tile->get().foregroundMod, *grass);
            EXPECT_EQ(tile->get().background, *cobblestone);
            EXPECT_EQ(tile->get().backgroundHueShift, MaterialHue{91});
            EXPECT_EQ(tile->get().backgroundColorVariant, MaterialColorVariant{3});
            EXPECT_EQ(tile->get().backgroundMod, *copper);
        };
        expectTile();
        auto objects = world.at_tile<Object>(chairPosition);
        ASSERT_TRUE(objects) << objects.error().what();
        ASSERT_EQ(objects->size(), 1u);
        auto const& chair = objects->front();
        EXPECT_EQ(chair->name(), String("woodenchair"));
        auto const chairId = chair->entity_id();

        auto empty = WorldStructure().store();
        ASSERT_TRUE(empty) << empty.error().what();
        for (auto const& flags : {JsonObject{}, JsonObject{{"playerSpawn", JsonArray{}}}}) {
            SCOPED_TRACE(flags.size());
            auto encoded = empty->set("flaggedBlocks", flags);
            ASSERT_TRUE(encoded) << encoded.error().what();
            auto candidate = WorldStructure::create(*encoded);
            ASSERT_TRUE(candidate) << candidate.error().what();
            auto rejected = world.set_central_structure(std::move(*candidate));
            ASSERT_FALSE(rejected);
            EXPECT_TRUE(rejected.error().is<OutOfRangeException>()) << rejected.error().what();
            EXPECT_EQ(world.central_structure().store(), *expected);
            expectTile();
            EXPECT_EQ(world.entity(chairId), chair);
            for (auto observer : {FIRST, SECOND}) {
                auto packets = world.get_outgoing_packets(observer);
                ASSERT_TRUE(packets) << packets.error().what();
                EXPECT_TRUE(packets->empty());
            }
        }

        auto joined = world.add_client(NEW_CLIENT, SpawnTarget{}, true);
        ASSERT_TRUE(joined && *joined);
        auto packets = world.get_outgoing_packets(NEW_CLIENT);
        ASSERT_TRUE(packets) << packets.error().what();
        ASSERT_EQ(packets->size(), 2u);
        auto start = as<WorldStartPacket>(packets->front());
        ASSERT_TRUE(start);
        EXPECT_EQ(start->playerStart, Vec2F(1020, 1024));
        EXPECT_EQ(start->playerRespawn, start->playerStart);
        auto update = as<CentralStructureUpdatePacket>(packets->back());
        ASSERT_TRUE(update);
        EXPECT_EQ(update->structureData, *expected);
    });

const GameTestRegistration WORLD_JOIN_PACKET_RETRY(
    "WorldServerJoin", "FailedStartupPacketAllowsSameIdRetryInOrder", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        Vec2F const position{1024, 1024};
        SpawnTarget const spawn = SpawnTargetPosition(position);

        auto empty = WorldStructure().store();
        ASSERT_TRUE(empty) << empty.error().what();
        auto encoded = empty->set("objects", JsonArray{JsonObject{{"position", JsonArray{1, 2}},
                                                                  {"name", "woodenchair"},
                                                                  {"direction", "left"}}});
        ASSERT_TRUE(encoded) << encoded.error().what();
        auto decoded = WorldStructure::create(*encoded);
        ASSERT_TRUE(decoded) << decoded.error().what();
        auto expectedStructure = decoded->store();
        ASSERT_TRUE(expectedStructure) << expectedStructure.error().what();
        auto& structure = WorldServerTestAccess::central_structure(world);
        structure = std::move(*decoded);

        auto failed = [&] {
            // The active structure is mutable; only the serialization-facing view is const.
            // An unencodable direction fails the real second packet's store.
            auto& object = const_cast<WorldStructure::Object&>(structure.objects().front());
            auto direction = std::exchange(object.direction, static_cast<Direction>(255));
            auto restore = make_scope_exit([&] { object.direction = direction; });
            return world.add_client(CLIENT, spawn, true);
        }();
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<MapException>()) << failed.error().what();
        EXPECT_FALSE(world.has_client(CLIENT));
        EXPECT_FALSE(world.get_outgoing_packets(CLIENT));

        auto retried = world.add_client(CLIENT, spawn, true);
        ASSERT_TRUE(retried) << retried.error().what();
        ASSERT_TRUE(*retried);
        auto packets = world.get_outgoing_packets(CLIENT);
        ASSERT_TRUE(packets) << packets.error().what();
        ASSERT_EQ(packets->size(), 2u);
        auto start = as<WorldStartPacket>((*packets)[0]);
        ASSERT_TRUE(start);
        EXPECT_EQ(start->clientId, CLIENT);
        EXPECT_EQ(start->playerStart, position);
        EXPECT_TRUE(start->localInterpolationMode);
        auto central = as<CentralStructureUpdatePacket>((*packets)[1]);
        ASSERT_TRUE(central);
        EXPECT_EQ(central->structureData, *expectedStructure);
    });

const GameTestRegistration WORLD_JOIN_HOOK_FAILURE(
    "WorldServerJoin", "HostFailureWithdrawsOnlyTheOriginalAdmission", [](GameTest& fixture) {
        for (bool replace : {false, true}) {
            SCOPED_TRACE(replace);
            auto created = create_scheduling_world(fixture.root());
            ASSERT_TRUE(created) << created.error().what();
            auto& world = **created;
            auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
            constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
            SpawnTarget const spawn = SpawnTargetPosition(Vec2F{1024, 1024});
            constexpr std::string_view FAILURE = "join hook host failure";
            auto script = std::make_shared<WorldServer::ScriptComponent>(fixture.root());
            WorldServerTestAccess::install_join_script(world, script);

            LuaCallbacks probe;
            ASSERT_TRUE(probe.register_callback("isJoined", [&](ConnectionId id) {
                return world.has_client(id);
            }));
            ASSERT_TRUE(
                probe.register_callback("fail",
                                        [&world, replace, spawn, failure = FAILURE](
                                            ConnectionId id) -> std::expected<void, StarException> {
                                            if (replace) {
                                                auto removed = world.remove_client(id);
                                                if (!removed)
                                                    return std::unexpected(
                                                        std::move(removed.error()));
                                                auto added = world.add_client(id, spawn, false);
                                                if (!added)
                                                    return std::unexpected(
                                                        std::move(added.error()));
                                                if (!*added)
                                                    return std::unexpected(StarException(
                                                        "replacement join was rejected"));
                                            }
                                            return std::unexpected(
                                                LuaHostError(std::string(failure)));
                                        }));
            ASSERT_TRUE(script->add_callbacks("probe", std::move(probe)));
            ASSERT_TRUE(script->init(world));
            ASSERT_TRUE(script->eval(R"LUA(
                function addClient(id, isLocal)
                    if isLocal then
                        world.setProperty("joinHookSawClient", probe.isJoined(id))
                        probe.fail(id)
                    end
                end
                function removeClient()
                    world.setProperty("removeHookRan", true)
                end
            )LUA"));

            testing::TestPartResultArray logged;
            auto joined = [&] {
                testing::ScopedFakeTestPartResultReporter
                    capture(testing::ScopedFakeTestPartResultReporter::
                                INTERCEPT_ONLY_CURRENT_THREAD,
                            &logged);
                return world.add_client(CLIENT, spawn, true);
            }();
            ASSERT_FALSE(joined);
            EXPECT_TRUE(joined.error().is<LuaHostError>()) << joined.error().what();
            EXPECT_NE(std::string_view(joined.error().what()).find(FAILURE),
                      std::string_view::npos);
            for (int i = 0; i < logged.size(); ++i)
                EXPECT_NE(std::string_view(logged.GetTestPartResult(i).message()).find(FAILURE),
                          std::string_view::npos);
            EXPECT_EQ(world.get_property("joinHookSawClient"), Json(true));
            EXPECT_EQ(world.get_property("removeHookRan", Json(false)), Json(replace));
            EXPECT_EQ(world.has_client(CLIENT), replace);
            auto packets = world.get_outgoing_packets(CLIENT);
            if (replace) {
                ASSERT_TRUE(packets) << packets.error().what();
                ASSERT_EQ(packets->size(), 2u);
                auto start = as<WorldStartPacket>((*packets)[0]);
                ASSERT_TRUE(start);
                EXPECT_FALSE(start->localInterpolationMode);
                EXPECT_TRUE(as<CentralStructureUpdatePacket>((*packets)[1]));
            } else {
                EXPECT_FALSE(packets);
            }
        }
    });

const GameTestRegistration WORKER_MULTIWORLD_DRAIN(
    "WorldServerThread", "IdleOwnersProgressAndRetireIndependently", [](GameTest& fixture) {
        using namespace std::chrono_literals;
        using Progress = std::counting_semaphore<>;
        std::array progress{Progress(0), Progress(0), Progress(0)};
        std::vector<std::shared_ptr<WorldServerThread>> workers;
        auto close = make_scope_exit([&] {
            for (auto& worker : workers)
                EXPECT_TRUE(worker->close());
        });
        for (unsigned i = 0; i < progress.size(); ++i) {
            auto world = create_scheduling_world(fixture.root());
            ASSERT_TRUE(world) << world.error().what();
            (*world)->set_expiry_time(0);
            auto thread =
                WorldServerThread::create(*world, ClientShipWorldId(Uuid(fixture.root().random())));
            ASSERT_TRUE(thread) << thread.error().what();
            workers.push_back(*thread);
            (*thread)->set_update_action(
                [&, i](WorldServerThread&, WorldServer&) -> std::expected<void, StarException> {
                    progress[i].release();
                    return {};
                });
            ASSERT_TRUE((*thread)->start());
        }
        for (auto& ticks : progress)
            ASSERT_TRUE(ticks.try_acquire_for(5s));
        ASSERT_TRUE(workers.front()->stop());
        auto stopped = workers.front()->snapshot().publication;
        auto active = workers.back()->snapshot().publication;
        do {
            ASSERT_TRUE(progress.back().try_acquire_for(5s));
        } while (workers.back()->snapshot().publication == active);
        EXPECT_EQ(workers.front()->snapshot().publication, stopped);
    });

const GameTestRegistration WORKER_PACKET_QUEUE_ORDER(
    "WorldServerThread", "PreservesPacketOrderAndFinalBatchesAcrossWorkerTicks",
    [](GameTest& fixture) {
        using namespace std::chrono_literals;
        auto world = create_scheduling_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto thread = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
        ASSERT_TRUE(thread) << thread.error().what();
        auto& worker = **thread;
        auto probe = std::make_shared<PacketQueueProbe>(fixture.root());
        std::counting_semaphore<3> publishedTick{0};
        std::counting_semaphore<4> resumeTick{0};
        auto close = make_scope_exit([&] {
            probe->resume.release();
            resumeTick.release(3);
            auto stopped = worker.stop();
            EXPECT_TRUE(stopped) << stopped.error().what();
            if (stopped && probe->in_world())
                EXPECT_TRUE((*world)->remove_entity(probe->entity_id(), false));
            EXPECT_TRUE(worker.close());
        });

        constexpr ConnectionId A = MIN_CLIENT_CONNECTION_ID + 2;
        constexpr ConnectionId B = main_to_sub_world_connection_id(MIN_CLIENT_CONNECTION_ID);
        constexpr ConnectionId C = main_to_sub_world_connection_id(MIN_CLIENT_CONNECTION_ID + 1);
        constexpr ClientSubWorldId B_WORLD = MIN_CLIENT_SUB_WORLD_ID;
        constexpr ClientSubWorldId C_WORLD = B_WORLD + 1;
        SpawnTarget const spawn = SpawnTargetPosition(probe->position());
        auto addedA = worker.add_client(A, spawn, true);
        ASSERT_TRUE(addedA && *addedA);
        auto addedB = worker.add_client(B, spawn, true, false, {}, B_WORLD);
        ASSERT_TRUE(addedB && *addedB);
        // The world owns the dispatch snapshot; the thread's client registry is
        // also used for migration and need not match the world.
        auto addedC = (*world)->add_client(C, spawn, true, false, {}, C_WORLD);
        ASSERT_TRUE(addedC && *addedC);
        ASSERT_TRUE((*world)->add_entity(probe));
        worker.set_pause(std::make_shared<std::atomic<bool>>(true));
        worker.set_update_action(
            [&, ticks = 0u](WorldServerThread&,
                            WorldServer&) mutable -> std::expected<void, StarException> {
                if (++ticks <= 3) {
                    publishedTick.release();
                    if (!resumeTick.try_acquire_for(5s))
                        return std::unexpected(StarException("packet queue tick was not released"));
                }
                return {};
            });

        auto ping = [](std::int64_t time) { return std::make_shared<PingPacket>(time); };
        auto const ack = std::make_shared<WorldStartAcknowledgePacket>();
        auto const requestId = Uuid(fixture.root().random());
        worker.push_incoming_packet(A, ack);
        worker.push_incoming_packets(B, {ack, ping(20)});
        worker.push_incoming_packets(A, {ping(10),
                                         std::make_shared<EntityMessagePacket>(probe->entity_id(),
                                                                               "gate", JsonArray{},
                                                                               requestId)});
        worker.push_incoming_packet(C, ack);
        worker.push_incoming_packet(A, ping(11));
        worker.push_incoming_packets(C, {ping(30)});
        ASSERT_TRUE(worker.start());

        ASSERT_TRUE(probe->entered.try_acquire_for(5s));
        auto initial = worker.snapshot();
        EXPECT_EQ(initial.roster->registered.size(), 2u);
        EXPECT_EQ(initial.roster->subWorlds.value(B), B_WORLD);
        worker.push_incoming_packet(A, ping(12));               // A's batch has already been taken.
        worker.push_incoming_packets(B, {ping(21), ping(22)});  // B's has not.
        probe->resume.release();
        ASSERT_TRUE(publishedTick.try_acquire_for(5s));
        auto pongs = [](List<std::shared_ptr<Packet>> const& packets) {
            List<std::int64_t> times;
            for (auto const& packet : packets)
                if (auto pong = as<PongPacket>(packet))
                    times.push_back(pong->time);
            return times;
        };
        auto firstA = worker.pull_outgoing_packets(A);
        ASSERT_EQ(firstA.size(), 5u);
        EXPECT_TRUE(as<WorldStartPacket>(firstA[0]));
        EXPECT_TRUE(as<CentralStructureUpdatePacket>(firstA[1]));
        EXPECT_EQ(pongs(firstA), (List<std::int64_t>{10, 11}));
        auto reply = as<EntityMessageResponsePacket>(firstA[3]);
        ASSERT_TRUE(reply && reply->response);
        EXPECT_EQ(reply->uuid, requestId);
        EXPECT_EQ(*reply->response, Json("resumed"));
        auto firstC = worker.pull_outgoing_packets(C);
        ASSERT_EQ(firstC.size(), 1u);
        auto firstGroupC = as<ClientSubWorldPackets>(firstC.front());
        ASSERT_TRUE(firstGroupC);
        EXPECT_EQ(firstGroupC->subWorldId, C_WORLD);
        EXPECT_EQ(pongs(firstGroupC->packets), (List<std::int64_t>{30}));

        // Leave B's earlier publication undrained so its final group must
        // follow that backlog even though B will no longer be in the world.
        worker.push_incoming_packets(B, {ping(23),
                                         std::make_shared<EntityMessagePacket>(probe->entity_id(),
                                                                               "fail", JsonArray{},
                                                                               requestId),
                                         ping(99)});
        testing::TestPartResultArray errors;
        bool secondPublished;
        {
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ALL_THREADS, &errors);
            resumeTick.release();
            secondPublished = publishedTick.try_acquire_for(5s);
        }
        ASSERT_TRUE(secondPublished);
        auto detached = worker.snapshot();
        EXPECT_EQ(detached.roster->detached, List<ConnectionId>{B});
        EXPECT_TRUE(initial.roster->detached.empty());
        ASSERT_EQ(errors.size(), 1);
        EXPECT_NE(std::string_view(errors.GetTestPartResult(0).message())
                      .find("packet queue probe failed"),
                  std::string_view::npos);
        EXPECT_EQ(pongs(worker.pull_outgoing_packets(A)), (List<std::int64_t>{12}));
        auto secondC = worker.pull_outgoing_packets(C);
        ASSERT_EQ(secondC.size(), 1u);
        auto emptyGroup = as<ClientSubWorldPackets>(secondC.front());
        ASSERT_TRUE(emptyGroup);
        EXPECT_EQ(emptyGroup->subWorldId, C_WORLD);
        EXPECT_TRUE(emptyGroup->packets.empty());

        worker.push_incoming_packet(B, ping(100));  // No longer a world client.
        worker.push_incoming_packets(C, {ping(31), ping(32)});
        resumeTick.release();
        ASSERT_TRUE(publishedTick.try_acquire_for(5s));
        EXPECT_TRUE(worker.pull_outgoing_packets(A).empty());
        auto thirdC = worker.pull_outgoing_packets(C);
        ASSERT_EQ(thirdC.size(), 1u);
        auto thirdGroupC = as<ClientSubWorldPackets>(thirdC.front());
        ASSERT_TRUE(thirdGroupC);
        EXPECT_EQ(pongs(thirdGroupC->packets), (List<std::int64_t>{31, 32}));
        resumeTick.release();
        ASSERT_TRUE(worker.stop());
        EXPECT_FALSE(worker.server_error_occurred());
        EXPECT_EQ(worker.snapshot().roster, detached.roster);

        auto finalB = worker.remove_client(B);
        ASSERT_TRUE(finalB) << finalB.error().what();
        ASSERT_EQ(finalB->size(), 2u);
        auto priorGroup = as<ClientSubWorldPackets>((*finalB)[0]);
        auto finalGroup = as<ClientSubWorldPackets>((*finalB)[1]);
        ASSERT_TRUE(priorGroup && finalGroup);
        EXPECT_EQ(priorGroup->subWorldId, B_WORLD);
        EXPECT_EQ(finalGroup->subWorldId, B_WORLD);
        EXPECT_EQ(pongs(priorGroup->packets), (List<std::int64_t>{20, 21, 22}));
        ASSERT_EQ(finalGroup->packets.size(), 2u);
        EXPECT_EQ(pongs(finalGroup->packets), (List<std::int64_t>{23}));
        EXPECT_TRUE(as<WorldStopPacket>(finalGroup->packets.back()));
        EXPECT_TRUE(worker.pull_outgoing_packets(B).empty());
        EXPECT_FALSE(worker.has_client(B));
        EXPECT_TRUE(worker.snapshot().roster->detached.empty());
        EXPECT_EQ(detached.roster->detached, List<ConnectionId>{B});

        worker.push_incoming_packets(A, {ping(13), ping(14)});
        auto finalA = worker.remove_client(A);
        ASSERT_TRUE(finalA) << finalA.error().what();
        ASSERT_EQ(finalA->size(), 3u);
        EXPECT_EQ(pongs(*finalA), (List<std::int64_t>{13, 14}));
        EXPECT_TRUE(as<WorldStopPacket>(finalA->back()));
    });

const GameTestRegistration TILE_PACKET_FAILURE_ORDER(
    "WorldServerTileEdits", "ReturnsApplicationFailuresBeforeInvalidIds", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        auto joined = world.add_client(CLIENT, SpawnTargetPosition(Vec2F(1024, 1024)), true);
        ASSERT_TRUE(joined && *joined);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT,
                                          {std::make_shared<WorldStartAcknowledgePacket>()}));
        ASSERT_TRUE(world.generate_region(RectI::with_size({1023, 1023}, {6, 4})));

        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt);
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));
        Vec2I const prefix{1024, 1024}, invalid{1025, 1024}, suffix{1026, 1024},
            occupied{1027, 1024};
        for (auto pos : {prefix, invalid, suffix, occupied}) {
            auto tile = world.modify_server_tile(pos);
            ASSERT_TRUE(tile && *tile);
            (*tile)->get().foreground = *dirt;
            (*tile)->get().background = pos == occupied ? *dirt : EMPTY_MATERIAL_ID;
            (*tile)->get().dungeonId = NO_DUNGEON_ID;
        }
        PlaceMaterial const valid{TileLayer::Background, *dirt, 17};
        PlaceMaterial const unknown{TileLayer::Background, missing, 23};
        auto request =
            std::make_shared<ModifyTileListPacket>(TileModificationList{{prefix, valid},
                                                                        {invalid, unknown},
                                                                        {suffix, valid},
                                                                        {occupied, valid}},
                                                   true);
        ASSERT_TRUE(world.handle_incoming_packets(CLIENT, {request}));
        EXPECT_EQ(world.material(prefix, TileLayer::Background), *dirt);
        EXPECT_EQ(world.material(suffix, TileLayer::Background), *dirt);
        EXPECT_EQ(world.material(invalid, TileLayer::Background), EMPTY_MATERIAL_ID);
        auto packets = world.get_outgoing_packets(CLIENT);
        ASSERT_TRUE(packets);
        List<Vec2I> refused;
        for (auto const& packet : *packets)
            if (auto failure = as<TileModificationFailurePacket>(packet))
                for (auto const& [pos, edit] : failure->modifications) {
                    auto material = std::get_if<PlaceMaterial>(&edit);
                    ASSERT_TRUE(material);
                    EXPECT_EQ(material->material, pos == invalid ? missing : *dirt);
                    EXPECT_EQ(material->materialHueShift, pos == invalid ? 23 : 17);
                    refused.push_back(pos);
                }
        EXPECT_EQ(refused, (List<Vec2I>{occupied, invalid}));
    });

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
        auto players = root.content().get<PlayerFactory>();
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
        // No entity moved: a changed observer window alone must invalidate
        // membership. A second empty snapshot must not repeat the retirement.
        auto away = replica->position() + Vec2F(128, 0);
        for (unsigned pass = 0; pass < 2; ++pass) {
            ASSERT_TRUE(WorldServerTestAccess::snapshot_region(**world, OBSERVER, away));
            auto packets = (*world)->get_outgoing_packets(OBSERVER);
            ASSERT_TRUE(packets);
            unsigned exits = 0;
            for (auto const& packet : *packets)
                if (auto destroy = as<EntityDestroyPacket>(packet);
                    destroy && destroy->entityId == id) {
                    EXPECT_FALSE(destroy->death);
                    ++exits;
                }
            EXPECT_EQ(exits, pass == 0 ? 1u : 0u);
        }
        ASSERT_TRUE(send());
        collect();
        EXPECT_EQ(creates, 2u);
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
            ->initialize(root.content()
                             .get<ObjectDatabase>()
                             .value()
                             ->get_config("woodenchair")
                             .value(),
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

const GameTestRegistration APPLY_TILE_EDITS_RETRY_CHAIN(
    "WorldServerTileEdits", "RetriesSupportChainDespiteTrailingRejections", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({1018, 1018}, {20, 16})));

        auto materials = fixture.root().content().get<MaterialDatabase>().value();
        auto dirt = materials->material_id("dirt");
        auto stone = materials->material_id("cobblestone");
        ASSERT_TRUE(dirt) << dirt.error().what();
        ASSERT_TRUE(stone) << stone.error().what();
        Vec2I const seed{1023, 1024}, near{1024, 1024}, middle{1025, 1024}, far{1026, 1024},
            tip{1027, 1024}, unsupported{1033, 1024}, trailing{1034, 1024};
        world.modify_server_tile(seed).value().value().get().background = *dirt;
        for (auto pos : {near, middle, far, tip, unsupported}) {
            auto& tile = world.modify_server_tile(pos).value().value().get();
            tile.foreground = tile.background = EMPTY_MATERIAL_ID;
        }

        PlaceMaterial const earth{.layer = TileLayer::Background,
                                  .material = *dirt,
                                  .materialHueShift = MaterialHue{13}};
        PlaceMaterial const rock{.layer = TileLayer::Background,
                                 .material = *stone,
                                 .materialHueShift = MaterialHue{17}};
        auto failures = world.apply_tile_modifications({{tip, earth},
                                                        {middle, earth},
                                                        {far, earth},
                                                        {unsupported, earth},
                                                        {near, earth},
                                                        {middle, rock},
                                                        {trailing, std::monostate{}}},
                                                       true);
        ASSERT_TRUE(failures) << failures.error().what();
        ASSERT_EQ(failures->size(), 3u);
        EXPECT_EQ((*failures)[0].first, middle);
        EXPECT_EQ(std::get<PlaceMaterial>((*failures)[0].second).material, *dirt);
        EXPECT_EQ((*failures)[1].first, unsupported);
        EXPECT_EQ((*failures)[2].first, trailing);
        EXPECT_TRUE(std::holds_alternative<std::monostate>((*failures)[2].second));

        // Rock reads the nearby write in the original pass and wins the
        // middle cell over earth, which can now only fail on retry.
        auto const& middleTile = world.get_server_tile(middle).value().get();
        EXPECT_EQ(middleTile.background, *stone);
        EXPECT_EQ(middleTile.backgroundHueShift, MaterialHue{17});
        for (auto pos : {near, far, tip}) {
            auto const& tile = world.get_server_tile(pos).value().get();
            EXPECT_EQ(tile.background, *dirt) << pos.x();
            EXPECT_EQ(tile.backgroundHueShift, MaterialHue{13}) << pos.x();
        }
        EXPECT_EQ(world.material(unsupported, TileLayer::Background), EMPTY_MATERIAL_ID);
    });

const GameTestRegistration APPLY_TILE_EDITS_COLOR(
    "WorldServerTileEdits", "HueResetAndColorVariantPublishOnlyAcceptedEdits",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI(1016, 1016, 1032, 1032)));

        auto materials = root.content().get<MaterialDatabase>().value();
        std::optional<MaterialId> multiColor;
        for (auto const& name : materials->material_names()) {
            auto id = materials->material_id(name).value();
            if (materials->is_multi_color(id).value()) {
                multiColor = id;
                break;
            }
        }
        ASSERT_TRUE(multiColor) << "test assets must contain a colorable material";
        ASSERT_EQ(materials->is_multi_color(STRUCTURE_MATERIAL_ID), false);

        Vec2I const tinted{1024, 1024}, plain{1025, 1024}, colorable{1026, 1024};
        for (auto pos : {tinted, plain}) {
            auto& tile = world.modify_server_tile(pos).value().value().get();
            tile.foreground = STRUCTURE_MATERIAL_ID;
            tile.foregroundHueShift = pos == tinted ? MaterialHue{13} : MaterialHue{0};
            tile.foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            tile.update_collision(CollisionKind::Block);
        }
        auto& colorTile = world.modify_server_tile(colorable).value().value().get();
        colorTile.background = *multiColor;
        colorTile.backgroundHueShift = 13;
        colorTile.backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;

        constexpr ConnectionId OBSERVER = MIN_CLIENT_CONNECTION_ID;
        NetCompatibilityRules const rules(OPEN_PROTOCOL_VERSION);
        auto state = WorldClientState::create(root);
        ASSERT_TRUE(state) << state.error().what();
        (*state)->set_net_compatibility_rules(rules);
        (*state)->set_window(RectI(1016, 1016, 1032, 1032));
        auto delta = (*state)->write_delta();
        ASSERT_TRUE(delta) << delta.error().what();
        auto added =
            world.add_client(OBSERVER, SpawnTargetPosition(Vec2F(tinted)), true, false, rules);
        ASSERT_TRUE(added && *added);
        ASSERT_TRUE(world.handle_incoming_packets(OBSERVER,
                                                  {std::make_shared<WorldStartAcknowledgePacket>(),
                                                   std::make_shared<WorldClientStateUpdatePacket>(
                                                       std::move(*delta))}));
        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, OBSERVER, Vec2F(tinted)));
        ASSERT_TRUE(world.get_outgoing_packets(OBSERVER));

        constexpr MaterialColorVariant VARIANT = 1;
        PlaceMaterialColor const foreground{.layer = TileLayer::Foreground, .color = VARIANT};
        PlaceMaterialColor const background{.layer = TileLayer::Background, .color = VARIANT};
        auto failures = world.apply_tile_modifications({{tinted, foreground},
                                                        {colorable, background},
                                                        {plain, foreground}},
                                                       true);
        ASSERT_TRUE(failures) << failures.error().what();
        ASSERT_EQ(failures->size(), 1u);
        EXPECT_EQ(failures->front().first, plain);
        auto const& tintedTile = world.get_server_tile(tinted).value().get();
        EXPECT_EQ(tintedTile.foregroundHueShift, MaterialHue{0});
        EXPECT_EQ(tintedTile.foregroundColorVariant, DEFAULT_MATERIAL_COLOR_VARIANT);
        EXPECT_EQ(colorTile.backgroundHueShift, MaterialHue{0});
        EXPECT_EQ(colorTile.backgroundColorVariant, VARIANT);

        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, OBSERVER, Vec2F(tinted)));
        auto packets = world.get_outgoing_packets(OBSERVER);
        ASSERT_TRUE(packets) << packets.error().what();
        unsigned hueUpdates = 0, variantUpdates = 0;
        for (auto const& packet : *packets) {
            auto update = as<TileUpdatePacket>(packet);
            if (!update)
                continue;
            EXPECT_NE(update->position, plain);
            if (update->position == tinted) {
                ++hueUpdates;
                EXPECT_EQ(update->tile.foregroundHueShift, MaterialHue{0});
                EXPECT_EQ(update->tile.foregroundColorVariant, DEFAULT_MATERIAL_COLOR_VARIANT);
            }
            if (update->position == colorable) {
                ++variantUpdates;
                EXPECT_EQ(update->tile.backgroundHueShift, MaterialHue{0});
                EXPECT_EQ(update->tile.backgroundColorVariant, VARIANT);
            }
        }
        EXPECT_EQ(hueUpdates, 1u);
        EXPECT_EQ(variantUpdates, 1u);
    });

const GameTestRegistration TILE_SECTOR_SNAPSHOT_BYTES(
    "WorldServerTilePackets", "SharesClippedSnapshotAndPreservesDeltaAndMissingBytes",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        constexpr auto EDGE = static_cast<int>(3 * WORLD_SECTOR_SIZE);
        auto created = WorldServer::create(root, Vec2U(EDGE + 5, EDGE + 3), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr ConnectionId FIRST = MIN_CLIENT_CONNECTION_ID;
        constexpr ConnectionId SECOND = FIRST + 1;
        Vec2I const position(EDGE + 3, EDGE + 1);
        NetCompatibilityRules const current(OPEN_PROTOCOL_VERSION), legacy(4u);
        ASSERT_EQ(world.add_client(FIRST, SpawnTargetPosition(Vec2F(position)), true, false,
                                   current),
                  true);
        ASSERT_EQ(world.add_client(SECOND, SpawnTargetPosition(Vec2F(position)), true, false,
                                   legacy),
                  true);

        TileArrayUpdatePacket expected;
        expected.min = {EDGE, EDGE};
        ASSERT_TRUE(expected.array.set_size({5, 3}));
        for (int x = 0; x < 5; ++x) {
            for (int y = 0; y < 3; ++y) {
                auto loaded = world.modify_server_tile(expected.min + Vec2I(x, y), false);
                ASSERT_TRUE(loaded && *loaded);
                auto& tile = (*loaded)->get();
                auto& net = expected.array(x, y);
                tile.foreground = net.foreground = static_cast<MaterialId>(0x100 + x);
                tile.background = net.background = static_cast<MaterialId>(0x200 + y);
                tile.foregroundHueShift = net.foregroundHueShift = static_cast<MaterialHue>(10 + y);
                tile.backgroundHueShift = net.backgroundHueShift = static_cast<MaterialHue>(20 + x);
                tile.foregroundColorVariant = net.foregroundColorVariant = 2;
                tile.backgroundColorVariant = net.backgroundColorVariant = 3;
                tile.foregroundMod = net.foregroundMod = 0x11;
                tile.backgroundMod = net.backgroundMod = 0x22;
                tile.foregroundModHueShift = net.foregroundModHueShift = 31;
                tile.backgroundModHueShift = net.backgroundModHueShift = 41;
                tile.update_collision(CollisionKind::None);
                tile.update_object_collision(CollisionKind::Platform);
                net.collision = CollisionKind::Platform;
                tile.liquid = LiquidStore::filled(1, x % 2 ? 0.25f : 0.5f);
                net.liquid = {1, static_cast<std::uint8_t>(x % 2 ? 63 : 127)};
                tile.blockBiomeIndex = net.blockBiomeIndex = 7;
                tile.environmentBiomeIndex = net.environmentBiomeIndex = 8;
                tile.dungeonId = net.dungeonId = static_cast<DungeonId>(300 + x + 5 * y);
            }
        }

        for (auto [observer, rules] : {std::pair{FIRST, current}, std::pair{SECOND, legacy}}) {
            auto state = WorldClientState::create(root);
            ASSERT_TRUE(state) << state.error().what();
            (*state)->set_net_compatibility_rules(rules);
            (*state)->set_window(RectI::with_size(expected.min, {5, 3}));
            auto stateDelta = (*state)->write_delta();
            ASSERT_TRUE(stateDelta) << stateDelta.error().what();
            ASSERT_TRUE(
                world.handle_incoming_packets(observer,
                                              {std::make_shared<WorldStartAcknowledgePacket>(),
                                               std::make_shared<WorldClientStateUpdatePacket>(
                                                   std::move(*stateDelta))}));
        }
        ASSERT_TRUE(
            WorldServerTestAccess::snapshot_region(world, {FIRST, SECOND}, Vec2F(position)));
        auto findSnapshot = [&](List<std::shared_ptr<Packet>> const& packets) {
            for (auto const& packet : packets) {
                if (auto snapshot = as<TileArrayUpdatePacket>(packet);
                    snapshot && snapshot->min == expected.min)
                    return snapshot;
            }
            return std::shared_ptr<TileArrayUpdatePacket>{};
        };
        auto expectBytes = [](Packet const& actual, Packet const& reference,
                              NetCompatibilityRules const& rules) {
            DataStreamBuffer actualBytes, referenceBytes;
            actualBytes.set_stream_compatibility_version(rules);
            referenceBytes.set_stream_compatibility_version(rules);
            ASSERT_TRUE(actual.write(actualBytes));
            ASSERT_TRUE(reference.write(referenceBytes));
            EXPECT_EQ(actualBytes.data(), referenceBytes.data());
        };
        auto first = world.get_outgoing_packets(FIRST);
        auto second = world.get_outgoing_packets(SECOND);
        ASSERT_TRUE(first && second);
        auto snapshot = findSnapshot(*first);
        ASSERT_TRUE(snapshot);
        ASSERT_EQ(snapshot, findSnapshot(*second));
        expectBytes(*snapshot, expected, current);
        expectBytes(*snapshot, expected, legacy);

        auto changed = world.modify_server_tile(position, false);
        ASSERT_TRUE(changed && *changed);
        (*changed)->get().foregroundHueShift = 91;
        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, FIRST, Vec2F(position)));
        auto packets = world.get_outgoing_packets(FIRST);
        ASSERT_TRUE(packets);
        TileUpdatePacket expectedDelta;
        expectedDelta.position = position;
        expectedDelta.tile = expected.array(3, 1);
        expectedDelta.tile.foregroundHueShift = 91;
        unsigned deltas = 0;
        for (auto const& packet : *packets) {
            if (auto delta = as<TileUpdatePacket>(packet)) {
                ++deltas;
                expectBytes(*delta, expectedDelta, current);
            }
        }
        EXPECT_EQ(deltas, 1u);
        expectBytes(*snapshot, expected, current);

        // Keep active metadata but withhold the block until encoding finishes.
        auto restore = WorldServerTestAccess::withhold_snapshot_tiles(world, SECOND, position);
        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, SECOND, Vec2F(position)));
        packets = world.get_outgoing_packets(SECOND);
        ASSERT_TRUE(packets);
        auto missing = findSnapshot(*packets);
        ASSERT_TRUE(missing);
        TileArrayUpdatePacket expectedMissing;
        expectedMissing.min = expected.min;
        ASSERT_TRUE(expectedMissing.array.set_size({5, 3}, NetTile{}));
        expectBytes(*missing, expectedMissing, legacy);
        expectedDelta.tile = {};
        deltas = 0;
        for (auto const& packet : *packets) {
            if (auto delta = as<TileUpdatePacket>(packet)) {
                ++deltas;
                expectBytes(*delta, expectedDelta, legacy);
            }
        }
        EXPECT_EQ(deltas, 1u);
    });

const GameTestRegistration ITEM_INDEPENDENT_PACKETS(
    "WorldServerTilePackets", "HandshakeAndWindowUpdatesDoNotRequireAnItemCatalog",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random()).value();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(directory)); });
        auto overlay = File::relative_to(directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto owned = plant_test_root(fixture, directory, overlay);
        ASSERT_TRUE(owned) << owned.error().what();
        auto& root = **owned;
        auto world = create_scheduling_world(root).value();
        auto close = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        ASSERT_EQ(world->add_client(CLIENT, SpawnTargetPosition(Vec2F(1024, 1024)), true), true);
        auto state = WorldClientState::create(root).value();
        RectI const window(1020, 1018, 1030, 1024);
        state->set_window(window);
        auto delta = state->write_delta().value();

        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(overlay, "broken.item")));
        ASSERT_TRUE(root.reload());
        auto catalog = root.content().get<ItemDatabase>();
        ASSERT_FALSE(catalog);
        ASSERT_TRUE(world->handle_incoming_packets(CLIENT, {}));
        auto received =
            world->handle_incoming_packets(CLIENT, {std::make_shared<WorldStartAcknowledgePacket>(),
                                                    std::make_shared<StepUpdatePacket>(1.0),
                                                    std::make_shared<WorldClientStateUpdatePacket>(
                                                        std::move(delta))});
        ASSERT_TRUE(received) << received.error().what();
        EXPECT_EQ(world->client_window(CLIENT), RectF(window));
    });

const GameTestRegistration TILE_DELTA_RECIPIENTS(
    "WorldServerTilePackets", "RoutesBothDamageLayersAndTileEditsAcrossTheSeam",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto materials = root.content().get<MaterialDatabase>().value();
        auto dirt = materials->material_id("dirt").value();
        auto parameters = materials->material_damage_parameters(dirt).value();
        constexpr ConnectionId WEST = MIN_CLIENT_CONNECTION_ID, EAST = WEST + 1;
        // Middle two cells straddle the seam and belong to both observers;
        // the outer cells are well outside the opposite monitoring border.
        std::array<Vec2I, 4> const sites{{{1792, 1024}, {2047, 1024}, {0, 1024}, {256, 1024}}};
        for (auto pos : sites)
            ASSERT_TRUE(world.generate_region(RectI::with_size(pos, {1, 1})));
        for (auto observer : {WEST, EAST}) {
            auto window =
                observer == WEST ? RectI(-288, 1016, 8, 1032) : RectI(-8, 1016, 288, 1032);
            ASSERT_EQ(world.add_client(observer, SpawnTargetPosition(Vec2F(0, 1024)), true), true);
            auto state = WorldClientState::create(root).value();
            state->set_window(window);
            auto delta = state->write_delta().value();
            ASSERT_TRUE(
                world.handle_incoming_packets(observer,
                                              {std::make_shared<WorldStartAcknowledgePacket>(),
                                               std::make_shared<WorldClientStateUpdatePacket>(
                                                   std::move(delta))}));
            ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, observer, {0, 1024}));
            ASSERT_TRUE(world.get_outgoing_packets(observer));
        }

        for (auto pos : sites) {
            auto tile = world.modify_server_tile(pos, false);
            ASSERT_TRUE(tile && *tile);
            auto& t = (*tile)->get();
            t.foreground = t.background = dirt;
            t.foregroundMod = t.backgroundMod = NO_MOD_ID;
            ASSERT_EQ(world.damage_tiles({pos}, TileLayer::Foreground, {},
                                         blockish_hit(parameters.get(), 0.25f)),
                      TileDamageResult::Normal);
            ASSERT_EQ(world.damage_tiles({pos}, TileLayer::Background, {},
                                         blockish_hit(parameters.get(), 0.5f)),
                      TileDamageResult::Normal);
        }
        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, {WEST, EAST}, {0, 1024}));
        HashMap<Vec2I, std::shared_ptr<TileUpdatePacket>> sharedEdits;
        for (auto observer : {WEST, EAST}) {
            auto packets = world.get_outgoing_packets(observer);
            ASSERT_TRUE(packets) << packets.error().what();
            std::array<unsigned, 4> updates{}, foreground{}, background{};
            for (auto const& packet : *packets) {
                if (auto edit = as<TileUpdatePacket>(packet)) {
                    auto it = std::ranges::find(sites, edit->position);
                    ASSERT_NE(it, sites.end());
                    ++updates[it - sites.begin()];
                    EXPECT_EQ(edit->tile.foreground, dirt);
                    auto& first = sharedEdits[edit->position];
                    if (!first)
                        first = edit;
                    EXPECT_EQ(first, edit);
                } else if (auto damage = as<TileDamageUpdatePacket>(packet)) {
                    auto it = std::ranges::find(sites, damage->position);
                    ASSERT_NE(it, sites.end());
                    bool const front = damage->layer == TileLayer::Foreground;
                    ++(front ? foreground : background)[it - sites.begin()];
                    EXPECT_FLOAT_EQ(damage->tileDamage.damage_percentage(), front ? 0.25f : 0.5f);
                }
            }
            std::array<unsigned, 4> const expected{observer == WEST ? 1u : 0u, 1, 1,
                                                   observer == EAST ? 1u : 0u};
            EXPECT_EQ(updates, expected);
            EXPECT_EQ(foreground, expected);
            EXPECT_EQ(background, expected);
        }

        // WEST consumes the first epoch. EAST lags across a second edit to
        // the same tile, and must see the final value exactly once.
        auto const pos = sites[1];
        world.modify_server_tile(pos, false).value().value().get().foregroundHueShift = 21;
        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, WEST, {0, 1024}));
        auto earlier = world.get_outgoing_packets(WEST);
        ASSERT_TRUE(earlier);
        world.modify_server_tile(pos, false).value().value().get().foregroundHueShift = 42;
        ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, {WEST, EAST}, {0, 1024}));
        auto expectEdit = [&](auto const& packets, unsigned hue) {
            unsigned count = 0;
            for (auto const& packet : packets)
                if (auto edit = as<TileUpdatePacket>(packet); edit && edit->position == pos) {
                    ++count;
                    EXPECT_EQ(edit->tile.foregroundHueShift, hue);
                }
            EXPECT_EQ(count, 1u);
        };
        expectEdit(*earlier, 21);
        for (auto observer : {WEST, EAST}) {
            auto packets = world.get_outgoing_packets(observer);
            ASSERT_TRUE(packets);
            expectEdit(*packets, 42);
        }
    });

const GameTestRegistration APPLY_TILE_EDITS_LIQUID(
    "WorldServerTileEdits", "AcceptsSubByteChangesAndReportsLiquidRefusals", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI(1016, 1016, 1032, 1032)));

        auto liquids = fixture.root().content().get<LiquidsDatabase>().value();
        auto water = liquids->liquid_id("water");
        auto lava = liquids->liquid_id("lava");
        ASSERT_TRUE(water) << water.error().what();
        ASSERT_TRUE(lava) << lava.error().what();
        Vec2I const open{1024, 1024}, source{1025, 1024}, blocked{1026, 1024}, missing{1027, -1};
        world.modify_server_tile(open).value().value().get().foreground = EMPTY_MATERIAL_ID;
        ASSERT_TRUE(world.set_liquid(open, *water, 0.25f, 0.75f));
        auto const before = world.get_server_tile(open).value().get().liquid.net_update();
        auto& sourceTile = world.modify_server_tile(source).value().value().get();
        sourceTile.foreground = EMPTY_MATERIAL_ID;
        sourceTile.liquid = LiquidStore::endless(*water, 2.0f);
        auto& blockedTile = world.modify_server_tile(blocked).value().value().get();
        blockedTile.foreground = STRUCTURE_MATERIAL_ID;
        blockedTile.update_collision(CollisionKind::Block);
        blockedTile.liquid = {};

        constexpr float DELTA = 0.00001f;
        auto failures = world.apply_tile_modifications({{source, PlaceLiquid{*lava, 0.5f}},
                                                        {open, PlaceLiquid{*water, DELTA}},
                                                        {blocked, PlaceLiquid{*water, 0.25f}},
                                                        {source, PlaceLiquid{*water, 0.125f}},
                                                        {missing, PlaceLiquid{*water, 0.25f}}},
                                                       true);
        ASSERT_TRUE(failures) << failures.error().what();
        ASSERT_EQ(failures->size(), 3u);
        EXPECT_EQ((*failures)[0].first, source);
        EXPECT_EQ((*failures)[1].first, blocked);
        EXPECT_EQ((*failures)[2].first, missing);
        auto const& updated = world.get_server_tile(open).value().get().liquid;
        EXPECT_FLOAT_EQ(updated.level, 0.25f + DELTA);
        EXPECT_FLOAT_EQ(updated.pressure, 0.75f);
        EXPECT_EQ(updated.net_update().level, before.level);
        EXPECT_EQ(sourceTile.liquid.liquid, *water);
        EXPECT_FLOAT_EQ(sourceTile.liquid.level, 1.125f);
        EXPECT_FLOAT_EQ(sourceTile.liquid.pressure, 2.0f);
        EXPECT_TRUE(sourceTile.liquid.source);
        EXPECT_EQ(blockedTile.liquid.liquid, EMPTY_LIQUID_ID);
        EXPECT_EQ(world.modify_tile(source, PlaceLiquid{EMPTY_LIQUID_ID, 0.0f}, true), false);
        EXPECT_EQ(world.modify_tile(open, PlaceLiquid{EMPTY_LIQUID_ID, 0.0f}, true), true);
        EXPECT_EQ(updated.liquid, EMPTY_LIQUID_ID);
        EXPECT_FLOAT_EQ(updated.pressure, 0.0f);

        // Public helpers still report no exception for refused edits. Unlike
        // modify_liquid, the direct setter remains usable by the liquid engine
        // without a foreground collision check.
        ASSERT_TRUE(world.modify_liquid(source, *lava, 0.75f, true));
        ASSERT_TRUE(world.set_liquid(source, EMPTY_LIQUID_ID, 0.0f, 0.0f));
        EXPECT_EQ(sourceTile.liquid.liquid, *water);
        EXPECT_FLOAT_EQ(sourceTile.liquid.level, 1.125f);
        ASSERT_TRUE(world.modify_liquid(blocked, *water, 0.5f));
        EXPECT_EQ(blockedTile.liquid.liquid, EMPTY_LIQUID_ID);
        ASSERT_TRUE(world.set_liquid(blocked, *water, 0.5f, 1.0f));
        EXPECT_EQ(blockedTile.liquid.liquid, *water);
        EXPECT_FLOAT_EQ(blockedTile.liquid.level, 0.5f);
        EXPECT_TRUE(world.modify_liquid(missing, *water, 0.5f));
        EXPECT_TRUE(world.set_liquid(missing, *water, 0.5f, 1.0f));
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

        auto materials = fixture.root().content().get<MaterialDatabase>();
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
        auto result = world.damage_tiles({{2048, 1024}, {-2, 1024}, east, protectedPos, west, east},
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
        auto dirt = (*root)->content().get<MaterialDatabase>().value()->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        auto supportTile = world.modify_server_tile(support);
        ASSERT_TRUE(supportTile && *supportTile);
        (*supportTile)->get().foreground = *dirt;
        (*supportTile)->get().update_collision(CollisionKind::Block);

        auto plant = create_felling_plant(**root, origin, false,
                                          {plant_felling_piece({0, 0}, 0, true),
                                           plant_felling_piece({-1, 2}, 1, true)});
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
        EXPECT_EQ(world.entity_ids().size(), 3u);  // Plant and two native PlantDrops.
    });

const GameTestRegistration BATCHED_TILE_DAMAGE_RECOVERY(
    "WorldServerTileDamage", "LargeRecoveryCommitsOnlyThePrefixBeforeABadBackground",
    [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({1024, 1024}, {18, 18})));
        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt);
        auto parameters = (*materials)->material_damage_parameters(*dirt);
        ASSERT_TRUE(parameters);
        auto const& rules = parameters->get();
        auto const dt = 0.05f / rules.recovery_fraction(1.f);
        auto const hit = blockish_hit(rules, 0.5f);
        List<Vec2I> positions;
        for (int x = 1024; x < 1042; ++x) {
            for (int y = 1024; y < 1042; ++y) {
                positions.emplace_back(x, y);
                auto tile = world.modify_server_tile({x, y});
                ASSERT_TRUE(tile && *tile);
                (*tile)->get().foreground = (*tile)->get().background = *dirt;
            }
        }
        for (auto layer : {TileLayer::Foreground, TileLayer::Background})
            ASSERT_EQ(world.damage_tiles(positions, layer, {}, hit), TileDamageResult::Normal);
        auto order = WorldServerTestAccess::damage_order(world);
        ASSERT_EQ(order.size(), positions.size());
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));
        auto split = order.size() / 2;
        auto invalid = world.modify_server_tile(order[split]);
        ASSERT_TRUE(invalid && *invalid);
        (*invalid)->get().background = missing;
        ASSERT_FALSE(WorldServerTestAccess::recover_blocks(world, dt));
        for (std::size_t i = 0; i < order.size(); ++i) {
            auto const& tile = world.get_server_tile(order[i]).value().get();
            EXPECT_FLOAT_EQ(tile.foregroundDamage.damage_percentage(), i <= split ? 0.45f : 0.5f);
            EXPECT_FLOAT_EQ(tile.backgroundDamage.damage_percentage(), i < split ? 0.45f : 0.5f);
        }
        (*invalid)->get().background = *dirt;
        ASSERT_TRUE(WorldServerTestAccess::recover_blocks(world, dt * 12));
        EXPECT_TRUE(WorldServerTestAccess::damage_order(world).empty());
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
        for (std::string_view name :
             {"wiringUpdate", "liquidUpdate", "fallingBlocksUpdate", "worldStorageTick",
              "worldStorageGenerate", "environmentUpdate"})
            timing[name] = JsonArray{64, 0};
        WorldServerTestAccess::set_configuration(world, JsonObject{{"high", std::move(timing)}});
        ASSERT_TRUE(world.set_fidelity(WorldServerFidelity::High));
        ASSERT_TRUE(world.generate_region(RectI::with_size({1022, 1022}, {6, 6})));
        ASSERT_TRUE(world.entity_ids().empty());

        auto materials = fixture.root().content().get<MaterialDatabase>();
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

        float const dt =
            std::min(1.0f / 60.0f, 0.125f / std::max(front->get().recovery_fraction(1.0f),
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
        std::sort(ids.begin(), ids.end());  // Drop IDs are assigned in publication order.
        auto frontDrop = as<ItemDrop>(world.entity(ids[0]));
        auto backDrop = as<ItemDrop>(world.entity(ids[1]));
        ASSERT_TRUE(frontDrop && frontDrop->item() && backDrop && backDrop->item());
        EXPECT_EQ(frontDrop->item()->name(), String("dirtmaterial"));
        EXPECT_EQ(backDrop->item()->name(), String("cobblestonematerial"));
    });

const GameTestRegistration SWAP_MIXED_LAYER_DAMAGE(
    "WorldServerTileSwap", "InterleavedLayersDamageEachWrappedTileOnce", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({-3, 1022}, {6, 6})));

        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        ASSERT_TRUE(dirt && stone);
        auto parameters = (*materials)->material_damage_parameters(*dirt);
        ASSERT_TRUE(parameters);
        ASSERT_GT(parameters->get().damage_fraction({TileDamageType::Blockish, 1.0f}), 0.0f);
        auto hit = blockish_hit(parameters->get(), 0.25f);
        Vec2I const east{0, 1024}, west{2047, 1024};
        for (auto const& pos : {east, west}) {
            auto tile = world.modify_server_tile(pos);
            ASSERT_TRUE(tile && *tile);
            (*tile)->get().foreground = (*tile)->get().background = *dirt;
            (*tile)->get().update_collision(CollisionKind::Block);
        }
        PlaceMaterial const foreground{TileLayer::Foreground, *stone, 37};
        PlaceMaterial const background{TileLayer::Background, *stone, 73};
        TileModificationList const edits{{east, background},       {{2048, 1024}, foreground},
                                         {{-1, 1024}, background}, {east, foreground},
                                         {east, background},       {west, foreground}};
        auto unplaced = world.replace_tiles(edits, hit, true);
        ASSERT_TRUE(unplaced) << unplaced.error().what();
        ASSERT_EQ(unplaced->size(), edits.size());
        for (std::size_t i = 0; i < edits.size(); ++i) {
            EXPECT_EQ((*unplaced)[i].first, edits[i].first);
            EXPECT_EQ(std::get<PlaceMaterial>((*unplaced)[i].second).layer,
                      std::get<PlaceMaterial>(edits[i].second).layer);
        }
        for (auto const& pos : {east, west}) {
            auto const& tile = world.get_server_tile(pos).value().get();
            EXPECT_EQ(tile.foreground, *dirt);
            EXPECT_EQ(tile.background, *dirt);
            EXPECT_FLOAT_EQ(tile.foregroundDamage.damage_percentage(), 0.25f);
            EXPECT_FLOAT_EQ(tile.backgroundDamage.damage_percentage(), 0.25f);
        }
        EXPECT_TRUE(world.entity_ids().empty());
    });

const GameTestRegistration SWAP_ROOTED_GROUP_DAMAGE(
    "WorldServerTileSwap", "GroupedSwingsReachARootedPlantOnce", [](GameTest& fixture) {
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

        Vec2I const origin{0, 1024}, support{0, 1023}, tip{-1, 1026};
        auto materials = (*root)->content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        ASSERT_TRUE(dirt && stone);
        auto& rootTile = world.modify_server_tile(support).value().value().get();
        rootTile.foreground = *dirt;
        rootTile.update_collision(CollisionKind::Block);
        auto plant = create_felling_plant(**root, origin, false,
                                          {plant_felling_piece({0, 0}, 0, true),
                                           plant_felling_piece({-1, 2}, 1, true)});
        ASSERT_TRUE(plant) << plant.error().what();
        ASSERT_TRUE(world.add_entity(*plant));
        ASSERT_EQ(rootTile.rootSource, origin);
        auto& tipTile = world.modify_server_tile(tip).value().value().get();
        tipTile.foreground = *dirt;
        tipTile.update_collision(CollisionKind::Block);

        PlaceMaterial const placement{TileLayer::Foreground, *stone, 0};
        TileModificationList const edits{{{2047, 1026}, placement},
                                         {support, placement},
                                         {{2048, 1023}, placement},
                                         {tip, placement}};
        TileDamage const half{TileDamageType::Plantish, 0.5f};
        TileDamage const quarter{TileDamageType::Plantish, 0.25f};
        for (auto const& pos : {support, tip})
            ASSERT_EQ(world.damage_would_destroy(pos, TileLayer::Foreground, half), false);
        ASSERT_EQ(world.damage_tiles({support}, TileLayer::Foreground, {}, quarter),
                  TileDamageResult::Normal);
        auto unplaced = world.replace_tiles(edits, half, true);
        ASSERT_TRUE(unplaced) << unplaced.error().what();
        EXPECT_EQ(unplaced->size(), edits.size());
        EXPECT_EQ((*plant)->pieces().size(), 2u);  // A per-tile hit would already fell it.
        auto last = world.replace_tiles(edits, quarter, true);
        ASSERT_TRUE(last) << last.error().what();
        EXPECT_EQ(last->size(), edits.size());
        EXPECT_TRUE((*plant)->pieces().empty());
        EXPECT_EQ(rootTile.foreground, *dirt);
        EXPECT_EQ(tipTile.foreground, *dirt);
    });

const GameTestRegistration SWAP_PLACEMENT_PREFLIGHT(
    "WorldServerTileSwap", "PreflightsSupportAndOccupancyBeforeRemoval", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({1014, 1014}, {28, 22})));
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        ASSERT_TRUE(dirt && stone);
        auto parameters = (*materials)->material_damage_parameters(*dirt);
        ASSERT_TRUE(parameters);
        ASSERT_GT(parameters->get().damage_fraction({TileDamageType::Blockish, 1.0f}), 0.0f);
        auto hit = blockish_hit(parameters->get(), 2.0f);

        Vec2I const isolated{1024, 1024}, occupied{1031, 1024};
        ASSERT_FALSE(world.is_tile_protected(isolated));
        ASSERT_FALSE(world.is_tile_protected(occupied));
        auto& lone = world.modify_server_tile(isolated).value().value().get();
        lone.foreground = *dirt;
        lone.foregroundHueShift = 61;
        lone.update_collision(CollisionKind::Block);
        auto const loneDungeon = lone.dungeonId;
        PlaceMaterial const placement{TileLayer::Foreground, *stone, 50};
        auto unplaced = world.replace_tiles({{isolated, placement}}, hit, true);
        ASSERT_TRUE(unplaced) << unplaced.error().what();
        ASSERT_EQ(unplaced->size(), 1u);
        EXPECT_EQ(lone.foreground, *dirt);
        EXPECT_EQ(lone.foregroundHueShift, 61);
        EXPECT_EQ(lone.dungeonId, loneDungeon);
        EXPECT_EQ(lone.get_collision(), CollisionKind::Block);
        EXPECT_TRUE(lone.foregroundDamage.healthy());
        EXPECT_TRUE(world.entity_ids().empty());

        for (int x = -3; x <= 3; ++x) {
            auto& floor = world.modify_server_tile(occupied + Vec2I(x, -1)).value().value().get();
            floor.foreground = *dirt;
            floor.update_collision(CollisionKind::Block);
        }
        auto chair = std::make_shared<BreakCountingChair>(root);
        ASSERT_TRUE(chair->initialize(root.content()
                                          .get<ObjectDatabase>()
                                          .value()
                                          ->get_config("woodenchair")
                                          .value(),
                                      JsonObject{}));
        ASSERT_TRUE(chair->set_tile_position(occupied));
        ASSERT_TRUE(world.add_entity(chair));
        auto& blocked = world.modify_server_tile(occupied).value().value().get();
        blocked.foreground = *dirt;
        blocked.foregroundHueShift = 62;
        auto const checks = chair->checks;
        EXPECT_EQ(world.replace_tile(occupied, placement, hit), false);
        EXPECT_EQ(blocked.foreground, *dirt);
        EXPECT_EQ(blocked.foregroundHueShift, 62);
        EXPECT_EQ(chair->checks, checks);
        ASSERT_EQ(world.entity_ids().size(), 1u);

        auto allowed = placement;
        allowed.collisionOverride = TileCollisionOverride::Empty;
        EXPECT_EQ(world.replace_tile(occupied, allowed, hit), true);
        EXPECT_EQ(blocked.foreground, *stone);
        EXPECT_EQ(blocked.foregroundHueShift, 50);
        EXPECT_EQ(blocked.collision, CollisionKind::None);
        EXPECT_EQ(blocked.dungeonId, CONSTRUCTION_DUNGEON_ID);
        EXPECT_TRUE(blocked.foregroundDamage.healthy());
        EXPECT_EQ(chair->checks, checks + 1);
        auto ids = world.entity_ids();
        ASSERT_EQ(ids.size(), 2u);
        auto drop = as<ItemDrop>(world.entity(ids[ids.front() == chair->entity_id() ? 1 : 0]));
        ASSERT_TRUE(drop && drop->item());
        EXPECT_EQ(drop->item()->name(), String("dirtmaterial"));
    });

namespace {
constexpr std::string_view SWAP_MOD_NAME = "tile-swap-test-ore";

std::expected<std::unique_ptr<Root>, StarException> tile_swap_test_root(GameTest& fixture,
                                                                        String const& directory) {
    auto materials = fixture.root().content().get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto id = static_cast<ModId>(FIRST_META_MOD - 1);
    while (id != 0 && (*materials)->is_valid_mod_id(id))
        --id;
    if ((*materials)->is_valid_mod_id(id))
        return std::unexpected(StarException("No free mod ID for tile swap fixture"));

    auto overlay = File::relative_to(directory, "assets");
    if (auto created = File::create_directories(overlay); !created)
        return std::unexpected(std::move(created.error()));
    Json const config =
        JsonObject{{"modId", id},
                   {"modName", String(SWAP_MOD_NAME)},
                   {"breaksWithTile", false},
                   {"itemDrop", "copperore"},
                   {"damageTable", JsonObject{{"damageFactors", JsonObject{{"blockish", 1}}},
                                              {"damageRecovery", 0},
                                              {"totalHealth", 1}}}};
    auto text = config.print_json();
    if (!text)
        return std::unexpected(std::move(text.error()));
    if (auto written =
            File::write_file(*text, File::relative_to(overlay, "tile-swap-test-ore.matmod"));
        !written)
        return std::unexpected(std::move(written.error()));
    return plant_test_root(fixture, directory, overlay);
}
}  // namespace

const GameTestRegistration SWAP_SEPARATE_MODS(
    "WorldServerTileSwap", "SeparateModsAreMinedOnlyByTheDamagePath", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto isolated = tile_swap_test_root(fixture, *directory);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        world.set_spawning_enabled(false);
        JsonObject timing{{"blockDamageUpdate", JsonArray{1, 0}}};
        for (std::string_view name :
             {"wiringUpdate", "liquidUpdate", "fallingBlocksUpdate", "worldStorageTick",
              "worldStorageGenerate", "environmentUpdate"})
            timing[name] = JsonArray{64, 0};
        WorldServerTestAccess::set_configuration(world, JsonObject{{"high", std::move(timing)}});
        ASSERT_TRUE(world.set_fidelity(WorldServerFidelity::High));
        ASSERT_TRUE(world.generate_region(RectI::with_size({1022, 1022}, {6, 6})));

        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        auto ore = (*materials)->mod_id(String(SWAP_MOD_NAME));
        ASSERT_TRUE(dirt && stone);
        ASSERT_TRUE(ore) << ore.error().what();
        ASSERT_EQ((*materials)->mod_breaks_with_tile(*ore), false);
        auto parameters = (*materials)->mod_damage_parameters(*ore);
        ASSERT_TRUE(parameters);
        ASSERT_GT(parameters->get().damage_fraction({TileDamageType::Blockish, 1.0f}), 0.0f);
        auto hit = blockish_hit(parameters->get(), 2.0f);
        Vec2I const pos{1024, 1024};
        auto& tile = world.modify_server_tile(pos).value().value().get();
        tile.foreground = tile.background = *dirt;
        tile.foregroundMod = tile.backgroundMod = *ore;
        tile.update_collision(CollisionKind::Block);
        TileModificationList const edits{{pos, PlaceMaterial{TileLayer::Background, *stone, 0}},
                                         {pos, PlaceMaterial{TileLayer::Foreground, *stone, 0}}};
        auto explicitSwap = world.replace_tiles(edits, hit);
        ASSERT_TRUE(explicitSwap) << explicitSwap.error().what();
        EXPECT_EQ(explicitSwap->size(), edits.size());
        EXPECT_EQ(tile.foregroundMod, *ore);
        EXPECT_EQ(tile.backgroundMod, *ore);
        EXPECT_TRUE(tile.foregroundDamage.healthy());
        EXPECT_TRUE(tile.backgroundDamage.healthy());
        EXPECT_TRUE(world.entity_ids().empty());

        auto damageOnly = world.replace_tiles(edits, hit, true);
        ASSERT_TRUE(damageOnly) << damageOnly.error().what();
        EXPECT_EQ(damageOnly->size(), edits.size());
        EXPECT_TRUE(tile.foregroundDamage.dead());
        EXPECT_TRUE(tile.backgroundDamage.dead());
        ASSERT_TRUE(world.update(1.0f / 60.0f));
        EXPECT_EQ(tile.foreground, *dirt);
        EXPECT_EQ(tile.background, *dirt);
        EXPECT_EQ(tile.foregroundMod, NO_MOD_ID);
        EXPECT_EQ(tile.backgroundMod, NO_MOD_ID);
        auto ids = world.entity_ids();
        ASSERT_EQ(ids.size(), 2u);
        for (auto id : ids) {
            auto drop = as<ItemDrop>(world.entity(id));
            ASSERT_TRUE(drop && drop->item());
            EXPECT_EQ(drop->item()->name(), String("copperore"));
        }
    });

const GameTestRegistration SWAP_DROP_COMMIT(
    "WorldServerTileSwap", "DoesNotReplayAfterOneDropWasPublished", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = tile_swap_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({1022, 1022}, {6, 6})));
        auto capacity = WorldServerTestAccess::limit_entity_ids(world, 500, 500);
        auto removeDrops = make_scope_exit([&] {
            for (auto id : world.entity_ids())
                EXPECT_TRUE(world.remove_entity(id, false));
        });

        auto materials = (*root)->content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto dirt = (*materials)->material_id("dirt");
        auto stone = (*materials)->material_id("cobblestone");
        auto ore = (*materials)->mod_id(String(SWAP_MOD_NAME));
        ASSERT_TRUE(dirt && stone);
        ASSERT_TRUE(ore) << ore.error().what();
        Vec2I const pos{1024, 1024};
        auto& tile = world.modify_server_tile(pos).value().value().get();
        tile.foreground = tile.background = *dirt;
        tile.foregroundMod = *ore;
        tile.update_collision(CollisionKind::Block);
        TileModificationList const edits{{pos, PlaceMaterial{TileLayer::Foreground, *stone, 35}}};
        TileDamage const hit{TileDamageType::Explosive, 1000.0f, 999};
        auto swapped = world.replace_tiles(edits, hit);
        ASSERT_FALSE(swapped);
        EXPECT_EQ(tile.foreground, *stone);
        EXPECT_EQ(tile.foregroundHueShift, 35);
        EXPECT_EQ(tile.foregroundMod, NO_MOD_ID);
        auto drop = as<ItemDrop>(world.entity(500));
        ASSERT_TRUE(drop && drop->item());
        EXPECT_EQ(drop->item()->name(), String("dirtmaterial"));

        ASSERT_TRUE(world.remove_entity(500, false));
        auto repeated = world.replace_tiles(edits, hit);
        ASSERT_TRUE(repeated) << repeated.error().what();
        EXPECT_EQ(repeated->size(), 1u);
        EXPECT_EQ(tile.foreground, *stone);
        EXPECT_TRUE(world.entity_ids().empty());
    });

const GameTestRegistration SWAP_MATERIAL_ITEM_PROTOCOL(
    "WorldServerTileSwap", "MaterialItemDoesNotRetryRejectedOrLegacySwapsAsDamage",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] {
            auto result = (*universe)->close();
            EXPECT_TRUE(result) << result.error().what();
        });
        auto player = (*universe)->client()->main_player();
        player->log().set_intro_complete(true);
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world && world->in_world());
        // The fixed packet fixture is not near the outpost's actual warp point.
        // Grant tool range after the handshake has assigned the player's privileges.
        player->set_admin(true);
        auto playerWorld = player->world();
        ASSERT_TRUE(playerWorld);
        ASSERT_EQ(&playerWorld->get(), world.get());
        ASSERT_TRUE(player->set_secret_property("building.blockSwap", true));
        ASSERT_EQ(player->get_secret_property("building.blockSwap"), Json(true));

        auto materials = root.content().get<MaterialDatabase>();
        auto items = root.content().get<ItemDatabase>();
        ASSERT_TRUE(materials && items);
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt);
        auto parameters = (*materials)->material_damage_parameters(*dirt);
        ASSERT_TRUE(parameters);
        auto coefficient = parameters->get().damage_fraction({TileDamageType::Beamish, 1.0f});
        ASSERT_GT(coefficient, 0);
        float const amount = 0.25f / coefficient;
        auto beamWithDamage =
            ItemDescriptor::create("beamaxe", 1, JsonObject{{"tileDamage", amount}});
        ASSERT_TRUE(beamWithDamage);
        auto configuredBeam = (*items)->item(std::move(*beamWithDamage));
        ASSERT_TRUE(configuredBeam && *configuredBeam);
        player->inventory()->set_essential_item(EssentialItem::BeamAxe, *configuredBeam);
        ASSERT_EQ(player->essential_item(EssentialItem::BeamAxe), *configuredBeam);

        Vec2I const pos{11, 11};
        NetTile solid;
        solid.foreground = *dirt;
        solid.background = EMPTY_MATERIAL_ID;
        solid.collision = CollisionKind::Block;
        solid.dungeonId = NO_DUNGEON_ID;
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        patch->min = {8, 8};
        ASSERT_TRUE(patch->array.set_size({7, 7}, solid));
        ASSERT_TRUE(world->handle_incoming_packets({patch}));
        player->aim(center_of_tile(pos));
        ASSERT_EQ(world->material(pos, TileLayer::Foreground), *dirt);
        ASSERT_EQ(world->is_tile_connectable(pos, TileLayer::Foreground, true), true);
        ASSERT_FALSE(world->is_tile_protected(pos));
        ASSERT_EQ(player->in_tool_range(center_of_tile(pos)), true);
        world->get_outgoing_packets();

        // Shutdown drains real server packets using the negotiated protocol.
        auto const negotiatedRules = world->client_state().net_compatibility_rules();
        auto restoreRules = make_scope_exit(
            [&] { world->client_state().set_net_compatibility_rules(negotiatedRules); });
        for (std::uint32_t version : {3, 4, 6, 7}) {
            SCOPED_TRACE(version);
            world->client_state().set_net_compatibility_rules(NetCompatibilityRules{version});
            bool const lethal = version == 3 || version == 6;
            TileDamageStatus status;
            if (lethal) {
                status.damage(parameters->get(), {},
                              {TileDamageType::Beamish, 0.875f / coefficient});
            }
            auto damageUpdate =
                std::make_shared<TileDamageUpdatePacket>(pos, TileLayer::Foreground, status);
            ASSERT_TRUE(world->handle_incoming_packets({damageUpdate}));
            bool const queuesSwap = version >= 6;
            TileModificationList unplaced;
            for (int attempt = 0; attempt < (queuesSwap ? 2 : 1); ++attempt) {
                SCOPED_TRACE(attempt);
                auto descriptor = ItemDescriptor::create("cobblestonematerial", 2);
                ASSERT_TRUE(descriptor);
                auto created = (*items)->item(std::move(*descriptor));
                ASSERT_TRUE(created) << created.error().what();
                auto item = as<MaterialItem>(*created);
                ASSERT_TRUE(item);
                ASSERT_NE(item->material_id(), *dirt);
                ASSERT_TRUE(item->init(*player, ToolHand::Primary));
                auto uninit = make_scope_exit([&] { EXPECT_TRUE(item->uninit()); });
                item->block_radius() = 1;
                ASSERT_TRUE(item->ready());
                auto fired = item->fire(FireMode::Primary, false, true);
                ASSERT_TRUE(fired) << fired.error().what();

                std::size_t replacements = 0, damageGroups = 0;
                for (auto const& packet : world->get_outgoing_packets()) {
                    if (auto swap = as<ReplaceTileListPacket>(packet)) {
                        ++replacements;
                        EXPECT_EQ(swap->applyDamage, version >= 7);
                        ASSERT_EQ(swap->modifications.size(), 1u);
                        EXPECT_EQ(swap->modifications.front().first, pos);
                        unplaced = swap->modifications;
                    } else if (auto hit = as<DamageTileGroupPacket>(packet)) {
                        ++damageGroups;
                        EXPECT_EQ(hit->layer, TileLayer::Foreground);
                        ASSERT_EQ(hit->tilePositions.size(), 1u);
                        EXPECT_EQ(hit->tilePositions.front(), pos);
                    }
                }
                bool const firstSwap = queuesSwap && attempt == 0;
                EXPECT_EQ(replacements, firstSwap ? 1u : 0u);
                EXPECT_EQ(damageGroups, queuesSwap ? 0u : 1u);
                EXPECT_EQ(item->count(), firstSwap ? 1u : 2u);
            }
            if (!unplaced.empty()) {
                // Until the authority replies, the second swing was rejected locally
                // for a pending edit; it must not fall back to a DamageTileGroupPacket.
                ASSERT_TRUE(world->handle_incoming_packets(
                    {std::make_shared<TileModificationFailurePacket>(std::move(unplaced))}));
            }
        }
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
    auto horizontal_distance = [columns](WorldStorage::Sector const& left,
                                         WorldStorage::Sector const& right) {
        auto lx = static_cast<std::uint64_t>(left[0]);
        auto rx = static_cast<std::uint64_t>(right[0]);
        auto dx = lx > rx ? lx - rx : rx - lx;
        return static_cast<unsigned>(
            std::min<std::uint64_t>(dx, static_cast<std::uint64_t>(columns) - dx));
    };
    auto distance_squared = [&](WorldStorage::Sector const& left,
                                WorldStorage::Sector const& right) {
        auto dx = horizontal_distance(left, right);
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
                nearest = std::min(nearest, distance_squared(sector, other));
            if (avoid)
                nearest = std::min(nearest, distance_squared(sector, *avoid));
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
        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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

        auto failingLayout = WorldLayout::create(root, layoutStore(true));
        ASSERT_TRUE(failingLayout) << failingLayout.error().what();
        (*world)->world_template()->set_world_layout(std::move(*failingLayout));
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
        auto prepared =
            generator.generate_sector_level(storage, sector, SectorGenerationLevel::BaseTiles);
        ASSERT_TRUE(prepared) << prepared.error().what();
        EXPECT_EQ(tileArray->tile(probe).blockBiomeIndex, 1);
        auto finalized =
            generator.generate_sector_level(storage, sector, SectorGenerationLevel::Finalize);
        ASSERT_TRUE(finalized) << finalized.error().what();
        EXPECT_EQ(tileArray->tile(probe).foreground, *dirt);
        EXPECT_EQ(tileArray->tile(probe).background, *dirt);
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

const GameTestRegistration WORLD_CONTENT_TICK(
    "WorldSnapshot", "ReloadInsideTimerPreservesTickAndQueuedWater", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto materials = fixture.root().content().get<MaterialDatabase>().value();
        auto liquids = fixture.root().content().get<LiquidsDatabase>().value();
        auto dirt = materials->material_id("dirt").value();
        auto stone = materials->material_id("cobblestone").value();
        auto water = liquids->liquid_id("water").value();
        auto dirtPatch =
            overlay + materials->material_asset(dirt).value().value().get().path + ".patch";
        auto waterPatch = overlay + liquids->liquid_settings(water).value().get().path + ".patch";
        auto drainPatch = File::relative_to(overlay, "liquids.config.patch");
        ASSERT_TRUE(File::create_directories(File::dir_name(dirtPatch)));
        ASSERT_TRUE(File::create_directories(File::dir_name(waterPatch)));
        ASSERT_TRUE(File::write_file(String(R"([{"op":"add","path":"/tickDelta","value":0}])"),
                                     waterPatch));
        ASSERT_TRUE(
            File::write_file(String(R"([{"op":"add","path":"/backgroundDrain","value":0.125}])"),
                             drainPatch));
        ASSERT_TRUE(File::write_file(String(R"([
          {"op":"add","path":"/falling","value":false},
          {"op":"add","path":"/cascading","value":false},
          {"op":"add","path":"/blocksLiquidFlow","value":true}
        ])"),
                                     dirtPatch));

        auto owned = plant_test_root(fixture, *directory, overlay);
        ASSERT_TRUE(owned) << owned.error().what();
        auto& root = **owned;
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        world.set_spawning_enabled(false);
        JsonObject timing{{"liquidUpdate", JsonArray{1, 0}},
                          {"liquidEngineBackgroundProcessingLimit", 256}};
        for (std::string_view name :
             {"wiringUpdate", "blockDamageUpdate", "fallingBlocksUpdate", "worldStorageTick",
              "worldStorageGenerate", "environmentUpdate"})
            timing[name] = JsonArray{64, 0};
        WorldServerTestAccess::set_configuration(world, JsonObject{{"high", std::move(timing)}});
        ASSERT_TRUE(world.set_fidelity(WorldServerFidelity::High));
        ASSERT_TRUE(world.generate_region(RectI(1016, 1016, 1032, 1032)));
        auto blocks = FallingBlocksWorld::create(world).value();
        auto fluid = LiquidWorld::create(world).value();
        Vec2I const probe(1024, 1024), source(1027, 1024), target(1027, 1023);
        auto& tile = world.modify_server_tile(probe).value().value().get();
        tile.foreground = dirt;
        tile.background = EMPTY_MATERIAL_ID;
        world.modify_server_tile(probe - Vec2I(0, 1)).value().value().get().background = stone;
        for (auto position : {source, target}) {
            auto& cell = world.modify_server_tile(position).value().value().get();
            cell.foreground = EMPTY_MATERIAL_ID;
            cell.background = stone;
        }
        ASSERT_TRUE(world.set_liquid(source, water, 1.0f, 1.0f));
        ASSERT_TRUE(world.activate_liquid_location(source));
        ASSERT_TRUE(world.update(0.025f));  // Activate water, but do not advance its disabled flow.
        auto original = root.content().capture();
        auto checkOld = [&] {
            EXPECT_EQ(root.assets_generation(), original.publication());
            EXPECT_EQ(blocks->source_behavior(probe), FallingBehavior::Stationary);
            EXPECT_TRUE(
                std::holds_alternative<CellularLiquidCollisionCell>(fluid->cell(probe).value()));
            EXPECT_EQ(fluid->drain_level(probe), 0.125f);
        };
        checkOld();

        ASSERT_TRUE(File::write_file(String(R"([{"op":"add","path":"/tickDelta","value":1}])"),
                                     waterPatch));
        ASSERT_TRUE(
            File::write_file(String(R"([{"op":"add","path":"/backgroundDrain","value":0.875}])"),
                             drainPatch));
        ASSERT_TRUE(File::write_file(String(R"([
          {"op":"add","path":"/falling","value":true},
          {"op":"add","path":"/cascading","value":false},
          {"op":"add","path":"/blocksLiquidFlow","value":false}
        ])"),
                                     dirtPatch));
        world.timer(0, [&](World&) -> std::expected<void, StarException> {
            if (auto committed = root.hot_reload(); !committed)
                return committed;
            checkOld();
            return {};
        });
        auto changed = world.update(0.025f);
        ASSERT_TRUE(changed) << changed.error().what();
        EXPECT_NE(root.assets_generation(), original.publication());
        EXPECT_EQ(world.liquid_level(source).liquid, water);
        EXPECT_EQ(world.liquid_level(target).liquid, EMPTY_LIQUID_ID);

        // No second activation: the new rules must process the existing queue.
        ASSERT_TRUE(world.update(0.025f));
        EXPECT_EQ(world.liquid_level(target).liquid, water);
        EXPECT_EQ(blocks->source_behavior(probe), FallingBehavior::Falling);
        EXPECT_TRUE(
            std::holds_alternative<CellularLiquidFlowCell<LiquidId>>(fluid->cell(probe).value()));
        EXPECT_EQ(fluid->drain_level(probe), 0.875f);
        {
            auto binding = original.bind();
            checkOld();
        }
        EXPECT_EQ(blocks->source_behavior(probe), FallingBehavior::Falling);
        EXPECT_EQ(fluid->drain_level(probe), 0.875f);
    });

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
        auto materials = fixture.root().content().get<MaterialDatabase>();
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
        auto materials = fixture.root().content().get<MaterialDatabase>();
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
        auto objects = fixture.root().content().get<ObjectDatabase>();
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
        auto materials = (*root)->content().get<MaterialDatabase>();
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
    ASSERT_TRUE(started && *started);
    auto stopped = (*server)->stop();
    EXPECT_TRUE(stopped) << (stopped ? "" : stopped.error().what());
    auto joined = (*server)->join();
    ASSERT_TRUE(joined && !*joined);
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto closed = (*server)->close();
        ASSERT_TRUE(closed) << closed.error().what();
    }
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

        // Configuration is validated under the lock, before starting any scripts.
        ASSERT_TRUE((*config)->set("clearUniverseFiles", "not a boolean"));
        auto rejected = UniverseServer::create(**root, universe);
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().is<JsonException>());
        ASSERT_EQ((*config)->get("lockProbeCount"), Json(1));
        ASSERT_TRUE((*config)->set("clearUniverseFiles", false));

        // CommandProcessor is built after universe init. Failure here must also
        // release the directory and allow another server to start.
        auto patch = File::relative_to(overlay, "universe_server.config.patch");
        auto original = File::read_file(patch);
        ASSERT_TRUE(original) << original.error().what();
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"add","path":"/scriptContexts/lockProbe","value":["/lock_probe.lua"]},
    {"op":"replace","path":"/commandProcessorScripts","value":false}
  ])"),
                                     patch));
        ASSERT_TRUE((*root)->hot_reload());
        auto failed = UniverseServer::create(**root, universe);
        ASSERT_FALSE(failed);
        ASSERT_EQ((*config)->get("lockProbeCount"), Json(2));

        ASSERT_TRUE(File::write_file(*original, patch));
        ASSERT_TRUE((*root)->hot_reload());
        auto successor = UniverseServer::create(**root, universe);
        ASSERT_TRUE(successor) << successor.error().what();
        EXPECT_EQ((*config)->get("lockProbeCount"), Json(3));
    });

constexpr char SAVED_UNIVERSE_UUID[] = "0123456789abcdef0123456789abcdef";
constexpr double SAVED_UNIVERSE_TIME = 30000;

std::expected<std::unique_ptr<Root>, StarException>
universe_settings_test_root(GameTest& fixture, String const& directory,
                            String const& overlay = {}) {
    auto settings = fixture.root_settings();
    if (!overlay.empty())
        settings.assetSources.push_back(overlay);
    settings.storageDirectory = directory;
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    auto root = Root::create(std::move(settings));
    if (!root)
        return std::unexpected(std::move(root.error()));
    auto config = (*root)->configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto result = (*config)->set("clearUniverseFiles", false); !result)
        return std::unexpected(std::move(result.error()));
    return root;
}

const GameTestRegistration WORKER_ERROR_SURVIVES_CLOSE(
    "ServerTest", "WorkerErrorSurvivesCloseAndCleanupRetry", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            String(R"([{"op":"replace","path":"/mainWakeupInterval","value":"invalid interval"}])"),
            File::relative_to(overlay, "universe_server.config.patch")));
        auto root =
            universe_settings_test_root(fixture, File::relative_to(*directory, "storage"), overlay);
        ASSERT_TRUE(root) << root.error().what();

        {
            auto server = UniverseServer::create(**root, File::relative_to(*directory, "clean"));
            ASSERT_TRUE(server) << server.error().what();
            auto started = (*server)->start();
            ASSERT_TRUE(started && *started);
            auto closed = (*server)->close();
            ASSERT_FALSE(closed);
            EXPECT_TRUE(closed.error().is<JsonException>()) << closed.error().what();
            EXPECT_NE(closed.error().what().find("Improper conversion to int"), std::string::npos);
        }

        auto universe = File::relative_to(*directory, "retry");
        auto server = UniverseServer::create(**root, universe);
        ASSERT_TRUE(server) << server.error().what();
        // Exclusive staging-file creation fails without changing the save itself.
        auto settingsStage = File::relative_to(universe, "universe.dat.new");
        auto indexPath = File::relative_to(universe, "tempworlds.index");
        auto indexStage = indexPath + ".new";
        ASSERT_TRUE(File::write_file(String("occupied"), settingsStage));
        auto started = (*server)->start();
        ASSERT_TRUE(started && *started);
        auto joined = (*server)->join();
        ASSERT_TRUE(joined && *joined);
        ASSERT_TRUE(File::remove(settingsStage));
        ASSERT_TRUE(File::remove(indexPath));
        ASSERT_TRUE(File::write_file(String("occupied"), indexStage));

        auto failed = (*server)->close();
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<JsonException>()) << failed.error().what();
        auto const& report = failed.error().what();
        EXPECT_NE(report.find("Improper conversion to int"), std::string::npos);
        EXPECT_NE(report.find("universe.dat.new"), std::string::npos);
        EXPECT_NE(report.find("tempworlds.index.new"), std::string::npos);
        ASSERT_TRUE(VersionedJson::read_file(File::relative_to(universe, "universe.dat")));
        ASSERT_TRUE(File::remove(indexStage));

        auto recovered = (*server)->close();
        ASSERT_FALSE(recovered);
        EXPECT_EQ(recovered.error().what(), report);
        ASSERT_TRUE(VersionedJson::read_file(indexPath));
        auto repeated = (*server)->close();
        ASSERT_FALSE(repeated);
        EXPECT_EQ(repeated.error().what(), report);
    });

std::expected<void, StarException> write_universe_settings_test_save(Root& root, String const& path,
                                                                     Json savedTime) {
    auto database = root.content().get<VersioningDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto settings =
        (*database)->make_current_versioned_json("UniverseSettings",
                                                 JsonObject{{"uuid", SAVED_UNIVERSE_UUID},
                                                            {"flags", JsonArray{"settingsProbe"}},
                                                            {"time", std::move(savedTime)}});
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    return VersionedJson::write_file(*settings, path);
}

List<String> universe_settings_backups(List<std::pair<String, bool>> const& entries) {
    List<String> backups;
    for (auto const& [name, isDirectory] : entries) {
        if (!isDirectory && name.utf8().starts_with("universe.dat.") &&
            name.utf8().ends_with(".fail"))
            backups.push_back(name);
    }
    return backups;
}

const GameTestRegistration FLAG_CATALOG_PRESERVES_SAVED_SETTINGS(
    "ServerTest", "FlagCatalogFailurePreservesSavedSettings", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto validOverlay = File::relative_to(*directory, "valid-assets");
        ASSERT_TRUE(File::create_directory(validOverlay));
        ASSERT_TRUE(
            File::write_file(String(R"([
                {"op":"add","path":"/settingsProbe","value":{"actions":[
                    {"type":"placeDungeon","targetInstance":"settingsProbeWorld",
                     "dungeonId":"settingsProbeDungeon","targetPosition":[7,11]}
                ]}}
            ])"),
                             File::relative_to(validOverlay, "universeflags.config.patch")));
        auto root = universe_settings_test_root(fixture, File::relative_to(*directory, "storage"),
                                                validOverlay);
        ASSERT_TRUE(root) << root.error().what();
        auto universe = File::relative_to(*directory, "universe");
        ASSERT_TRUE(File::create_directory(universe));
        auto path = File::relative_to(universe, "universe.dat");
        auto written = write_universe_settings_test_save(**root, path, SAVED_UNIVERSE_TIME);
        ASSERT_TRUE(written) << written.error().what();
        auto original = File::read_file(path);
        ASSERT_TRUE(original) << original.error().what();

        auto invalidOverlay = File::relative_to(*directory, "invalid-assets");
        ASSERT_TRUE(File::create_directory(invalidOverlay));
        ASSERT_TRUE(
            File::write_file(String(R"([
                {"op":"add","path":"/invalidSettingsProbe","value":{"actions":[
                    {"type":"invalidSettingsAction"}
                ]}}
            ])"),
                             File::relative_to(invalidOverlay, "universeflags.config.patch")));
        auto badRoot = universe_settings_test_root(fixture, File::relative_to(*directory, "bad"),
                                                   invalidOverlay);
        ASSERT_TRUE(badRoot) << badRoot.error().what();
        auto failed = UniverseServer::create(**badRoot, universe);
        ASSERT_FALSE(failed);
        auto const& failure = failed.error().diagnostic_summary();
        EXPECT_EQ(failure->asset, "/universeflags.config");
        EXPECT_NE(failure->reason.find("invalidSettingsAction"), std::string::npos);
        auto retained = File::read_file(path);
        ASSERT_TRUE(retained) << retained.error().what();
        EXPECT_EQ(*retained, *original);
        auto entries = File::directory_entries(universe);
        ASSERT_TRUE(entries) << entries.error().what();
        EXPECT_TRUE(universe_settings_backups(*entries).empty());

        auto restored = UniverseServer::create(**root, universe);
        ASSERT_TRUE(restored) << restored.error().what();
        auto settings = (*restored)->universe_settings();
        EXPECT_EQ(settings->uuid().hex(), SAVED_UNIVERSE_UUID);
        EXPECT_EQ(settings->flags(), StringSet{"settingsProbe"});
        EXPECT_TRUE(settings->has_flag("settingsProbe"));
        EXPECT_TRUE(settings->pull_pending_flag_actions().empty());
        auto actions = settings->current_flag_actions_for_instance_world("settingsProbeWorld");
        ASSERT_EQ(actions.size(), 1u);
        EXPECT_EQ(actions.front().dungeonId, "settingsProbeDungeon");
        auto clock = (*restored)->universe_clock();
        EXPECT_TRUE(clock->running());
        EXPECT_GE(clock->time(), SAVED_UNIVERSE_TIME);
        EXPECT_LT(clock->time(), SAVED_UNIVERSE_TIME + 60);
        auto closed = (*restored)->close();
        EXPECT_TRUE(closed) << (closed ? "" : closed.error().what());
    });

const GameTestRegistration MALFORMED_UNIVERSE_SETTINGS_RECOVER(
    "ServerTest", "MalformedSavedSettingsRecoverToDefaults", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = universe_settings_test_root(fixture, File::relative_to(*directory, "storage"));
        ASSERT_TRUE(root) << root.error().what();
        auto universe = File::relative_to(*directory, "universe");
        ASSERT_TRUE(File::create_directory(universe));
        auto path = File::relative_to(universe, "universe.dat");
        auto written = write_universe_settings_test_save(**root, path, "invalid time");
        ASSERT_TRUE(written) << written.error().what();
        auto malformed = File::read_file(path);
        ASSERT_TRUE(malformed) << malformed.error().what();

        auto server = UniverseServer::create(**root, universe);
        ASSERT_TRUE(server) << server.error().what();
        auto settings = (*server)->universe_settings();
        EXPECT_NE(settings->uuid().hex(), SAVED_UNIVERSE_UUID);
        EXPECT_TRUE(settings->flags().empty());
        auto clock = (*server)->universe_clock();
        EXPECT_TRUE(clock->running());
        EXPECT_GE(clock->time(), 0.0);
        EXPECT_LT(clock->time(), 60.0);
        auto exists = File::exists(path);
        ASSERT_TRUE(exists) << exists.error().what();
        EXPECT_FALSE(*exists);
        auto entries = File::directory_entries(universe);
        ASSERT_TRUE(entries) << entries.error().what();
        auto backups = universe_settings_backups(*entries);
        ASSERT_EQ(backups.size(), 1u);
        auto backup = File::read_file(File::relative_to(universe, backups.front()));
        ASSERT_TRUE(backup) << backup.error().what();
        EXPECT_EQ(*backup, *malformed);

        auto closed = (*server)->close();
        ASSERT_TRUE(closed) << closed.error().what();
        auto saved = VersionedJson::read_file(path);
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(saved->content.get<String>("uuid"), settings->uuid().hex());
        EXPECT_EQ(saved->content.get<JsonArray>("flags"), JsonArray{});
        auto savedTime = saved->content.get<double>("time");
        ASSERT_TRUE(savedTime) << savedTime.error().what();
        EXPECT_GE(*savedTime, 0.0);
        EXPECT_LT(*savedTime, 60.0);
    });

const GameTestRegistration RESTORED_UNIVERSE_SETTINGS_PRESERVE_RNG(
    "ServerTest", "RestoredSettingsDoNotGenerateUuid", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = universe_settings_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto uuid = Uuid::from_hex(SAVED_UNIVERSE_UUID);
        ASSERT_TRUE(uuid) << uuid.error().what();
        constexpr std::uint64_t SEED = 0x48e2af0b;
        (*root)->random().seed(SEED);
        RandomSource control(SEED);
        auto restored =
            UniverseSettings::create(**root, UniverseSettings::Stored{*uuid, {"settingsProbe"}});
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ((*restored)->uuid(), *uuid);
        EXPECT_EQ((*restored)->flags(), StringSet{"settingsProbe"});
        EXPECT_EQ((*root)->random().next_u64(), control.next_u64());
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
        auto expectedWiring = Json(medium).get<Vec2U>("wiringUpdate");
        ASSERT_FALSE(missingWiring);
        ASSERT_FALSE(expectedWiring);
        EXPECT_EQ(missingWiring.error().what(), expectedWiring.error().what());
        EXPECT_EQ(world->current_step(), 1u);
        EXPECT_EQ(triggered, 1u);  // Earlier timer effects survive the scheduling failure.

        medium["wiringUpdate"] = JsonArray{1, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto malformedLiquid = world->update(0.025f);
        auto expectedLiquid = Json(medium).get<Vec2U>("liquidUpdate");
        ASSERT_FALSE(malformedLiquid);
        ASSERT_FALSE(expectedLiquid);
        EXPECT_EQ(malformedLiquid.error().what(), expectedLiquid.error().what());
        EXPECT_EQ(world->current_step(), 2u);
        EXPECT_EQ(triggered, 1u);

        medium["liquidUpdate"] = JsonArray{1, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto malformedLimit = world->update(0.025f);
        ASSERT_FALSE(malformedLimit);
        auto detail = malformedLimit.error().diagnostic_summary()->json;
        ASSERT_TRUE(detail);
        EXPECT_EQ(detail->path(), "liquidEngineBackgroundProcessingLimit");
        EXPECT_EQ(detail->expected, "unsigned int");
        EXPECT_EQ(detail->actual, "bool");
        EXPECT_EQ(world->current_step(), 3u);

        // On step 4 this liquid interval does not run: its invalid limit must not
        // mask the missing falling-block timing that is actually used next.
        medium["liquidUpdate"] = JsonArray{3, 0};
        WorldServerTestAccess::set_configuration(*world, JsonObject{{"medium", medium}});
        ASSERT_TRUE(world->set_fidelity(WorldServerFidelity::Medium));
        auto missingFalling = world->update(0.025f);
        auto expectedFalling = Json(medium).get<Vec2U>("fallingBlocksUpdate");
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
        ASSERT_TRUE((*root)->content().get<ItemDatabase>());
        ASSERT_TRUE((*root)->content().get<ImageMetadataDatabase>());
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
            EXPECT_EQ(saplingItem.parameters().get<String>("stemName"), String("pineytree"));
            EXPECT_EQ(saplingItem.parameters().get<String>("foliageName"), String("pinefoliage"));
            EXPECT_EQ(saplingItem.parameters().get<std::int64_t>("stemHueShift"), 12);
            EXPECT_EQ(saplingItem.parameters().get<std::int64_t>("foliageHueShift"), 31);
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
        ASSERT_TRUE((*root)->content().get<ParticleDatabase>());
        ASSERT_TRUE((*root)->content().get<ImageMetadataDatabase>());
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
        ASSERT_TRUE((*root)->content().get<ParticleDatabase>());
        ASSERT_TRUE((*root)->content().get<ImageMetadataDatabase>());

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

constexpr Vec2U TOPOLOGY_WORLD_SIZE{128, 128};

Json topology_layer(int start, JsonArray boundaries, std::initializer_list<BiomeIndex> biomes) {
    JsonArray cells;
    for (auto biome : biomes) {
        WorldRegion region;
        region.blockBiomeIndex = biome;
        region.environmentBiomeIndex = biome;
        region.regionLiquids = {};
        cells.push_back(region.to_json());
    }
    return JsonObject{{"yStart", start},
                      {"boundaries", std::move(boundaries)},
                      {"cells", std::move(cells)}};
}

std::expected<std::shared_ptr<WorldLayout>, StarException> topology_layout(Root& root,
                                                                           JsonArray layers) {
    auto biome = Biome{}.to_json();
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    return WorldLayout::create(root, JsonObject{{"worldSize", JsonArray{TOPOLOGY_WORLD_SIZE[0],
                                                                        TOPOLOGY_WORLD_SIZE[1]}},
                                                {"biomes", JsonArray{*biome, *biome}},
                                                {"terrainSelectors", JsonArray{}},
                                                {"layers", std::move(layers)},
                                                {"regionBlending", 0},
                                                {"playerStartSearchRegions", JsonArray{}}});
}

const GameTestRegistration LAYOUT_ADD_REGION(
    "WorldLayoutTopology", "AddsAtWrappedCoordinatesAndTheExactLayerStart", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto layout = [&] {
            return topology_layout(root, {topology_layer(16, {}, {2}),
                                          topology_layer(64, {32, 32, 80}, {1, 1, 2, 1})});
        };
        auto parameters = std::make_shared<TerrestrialWorldParameters>();
        parameters->worldSize = TOPOLOGY_WORLD_SIZE;
        parameters->coreLayer.layerMinHeight = 16;
        parameters->coreLayer.layerBaseHeight = 16;
        parameters->subsurfaceLayer.layerMinHeight = 32;
        parameters->surfaceLayer.layerMinHeight = 64;
        parameters->surfaceLayer.layerBaseHeight = 64;
        parameters->atmosphereLayer.layerMinHeight = 100;
        parameters->spaceLayer.layerMinHeight = 116;
        for (auto layer : {std::ref(parameters->coreLayer), std::ref(parameters->subsurfaceLayer),
                           std::ref(parameters->surfaceLayer),
                           std::ref(parameters->atmosphereLayer), std::ref(parameters->spaceLayer)})
            layer.get().primaryRegion.biome = "garden";

        std::optional<Json> canonical;
        for (int x : {0, -128, 128}) {
            SCOPED_TRACE(x);
            auto worldLayout = layout();
            ASSERT_TRUE(worldLayout) << worldLayout.error().what();
            auto& regions = **worldLayout;
            auto preview = regions.preview_add_biome_region({x, 64}, 9);
            ASSERT_TRUE(preview) << preview.error().what();
            EXPECT_EQ(*preview, (List<RectI>{RectI{-4, 64, 5, 128}}));
            auto applied =
                regions.add_biome_region(*parameters, 42, {x, 64}, "garden", "largeClumps", 9);
            ASSERT_TRUE(applied) << applied.error().what();
            auto stored = regions.to_json();
            ASSERT_TRUE(stored) << stored.error().what();
            auto layers = stored->get<JsonArray>("layers");
            ASSERT_TRUE(layers);
            EXPECT_EQ((*layers)[0].get<JsonArray>("boundaries").value(), JsonArray{});
            EXPECT_EQ((*layers)[1].get<JsonArray>("boundaries").value(),
                      (JsonArray{5, 32, 32, 80, 124}));
            for (int sample : {2, 126}) {
                auto weighting = regions.get_weighting(sample, 64);
                ASSERT_FALSE(weighting.empty());
                EXPECT_EQ(weighting.front().region.get().blockBiomeIndex, 3);
            }
            if (canonical)
                EXPECT_EQ(*stored, *canonical);
            else
                canonical = std::move(*stored);
        }

        // The selected X is an existing boundary and is followed by a zero-width cell.
        auto oneColumn = layout();
        ASSERT_TRUE(oneColumn);
        auto& regions = **oneColumn;
        auto preview = regions.preview_add_biome_region({32, 64}, 1);
        ASSERT_TRUE(preview);
        EXPECT_EQ(*preview, (List<RectI>{RectI{31, 64, 32, 128}}));
        auto applied =
            regions.add_biome_region(*parameters, 42, {32, 64}, "garden", "largeClumps", 1);
        ASSERT_TRUE(applied) << applied.error().what();
        for (auto [pos, index] : {std::pair{Vec2I{31, 64}, 1}, std::pair{Vec2I{32, 64}, 3},
                                  std::pair{Vec2I{33, 64}, 2}, std::pair{Vec2I{32, 63}, 2}}) {
            auto weighting = regions.get_weighting(pos[0], pos[1]);
            ASSERT_FALSE(weighting.empty());
            EXPECT_EQ(weighting.front().region.get().blockBiomeIndex, index);
        }

        auto before = regions.to_json();
        ASSERT_TRUE(before);
        auto noWidth = regions.preview_add_biome_region({32, 64}, 0);
        ASSERT_TRUE(noWidth);
        EXPECT_TRUE(noWidth->empty());
        ASSERT_TRUE(regions.add_biome_region(*parameters, 42, {32, 64}, "not-a-biome", "", 0));
        auto after = regions.to_json();
        ASSERT_TRUE(after);
        EXPECT_EQ(*after, *before);

        auto worldTemplate = WorldTemplate::create(root, TOPOLOGY_WORLD_SIZE);
        ASSERT_TRUE(worldTemplate);
        auto configured = (*worldTemplate)->set_world_parameters(parameters);
        ASSERT_TRUE(configured) << configured.error().what();
        EXPECT_FALSE((*worldTemplate)->preview_add_biome_region({32, 64}, 9));
        EXPECT_FALSE((*worldTemplate)->preview_expand_biome_region({32, 64}, 9));
        EXPECT_FALSE((*worldTemplate)->add_biome_region({32, 64}, "garden", "largeClumps", 9));
        EXPECT_FALSE((*worldTemplate)->expand_biome_region({32, 64}, 9));
        (*worldTemplate)->set_world_layout(*oneColumn);
        EXPECT_TRUE((*worldTemplate)->in_surface_layer({-128, 64}));
        EXPECT_FALSE((*worldTemplate)->in_surface_layer({128, 63}));
        auto belowFirst = regions.preview_add_biome_region({32, -1}, 1);
        ASSERT_TRUE(belowFirst);
        EXPECT_EQ(*belowFirst, (List<RectI>{RectI{31, 16, 32, 64}}));

        auto full = regions.preview_add_biome_region({32, 64}, 150);
        ASSERT_TRUE(full);
        EXPECT_EQ(*full, (List<RectI>{RectI{0, 64, 128, 128}}));
        ASSERT_TRUE(
            regions.add_biome_region(*parameters, 42, {32, 64}, "garden", "largeClumps", 150));
        auto filled = regions.get_weighting(127, 64);
        ASSERT_FALSE(filled.empty());
        EXPECT_EQ(filled.front().region.get().blockBiomeIndex, 4);

        auto empty = topology_layout(root, {});
        ASSERT_TRUE(empty);
        (*worldTemplate)->set_world_layout(*empty);
        EXPECT_FALSE((*worldTemplate)->in_surface_layer({0, 64}));
        auto emptyAdd = (*empty)->preview_add_biome_region({0, 64}, 9);
        auto emptyExpand = (*empty)->preview_expand_biome_region({0, 64}, 9);
        ASSERT_TRUE(emptyAdd && emptyExpand);
        EXPECT_TRUE(emptyAdd->empty());
        EXPECT_TRUE(emptyExpand->empty());
    });

const GameTestRegistration LAYOUT_INDEPENDENT_ENDS(
    "WorldLayoutTopology", "LegacyEqualSeamEndsExpandIndependentlyAndCanFillTheLayer",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto legacy = topology_layout(root, {topology_layer(16, {}, {1}),
                                             topology_layer(64, {20, 90}, {1, 2, 1})});
        ASSERT_TRUE(legacy) << legacy.error().what();
        // The two ends have identical stored fields, but neither legacy nor newly stored
        // independent regions should be interpreted as sharing the whole wrapped span.
        auto saved = (*legacy)->to_json();
        ASSERT_TRUE(saved);
        auto reloaded = WorldLayout::create(root, *saved);
        ASSERT_TRUE(reloaded) << reloaded.error().what();

        List<RectI> const leftAdded{RectI{20, 64, 30, 128}, RectI{-10, 64, 0, 128}};
        List<RectI> const rightAdded{RectI{128, 64, 129, 128}, RectI{89, 64, 90, 128}};
        for (auto const& layout : {*legacy, *reloaded}) {
            auto left = layout->preview_expand_biome_region({5 - 128, 64}, 40);
            auto right = layout->preview_expand_biome_region({100 + 128, 64}, 40);
            ASSERT_TRUE(left && right);
            EXPECT_EQ(*left, leftAdded);
            EXPECT_EQ(*right, rightAdded);
        }
        ASSERT_TRUE((*legacy)->expand_biome_region({5 - 128, 64}, 40));
        auto grown = (*legacy)->to_json();
        ASSERT_TRUE(grown);
        auto grownLayers = grown->get<JsonArray>("layers");
        ASSERT_TRUE(grownLayers);
        EXPECT_EQ((*grownLayers)[1].get<JsonArray>("boundaries").value(), (JsonArray{30, 90, 118}));

        auto full = (*reloaded)->preview_expand_biome_region({50, 64}, 150);
        ASSERT_TRUE(full);
        EXPECT_EQ(*full, (List<RectI>{RectI{0, 64, 128, 128}}));
        ASSERT_TRUE((*reloaded)->expand_biome_region({50, 64}, 150));
        auto fullLayout = (*reloaded)->to_json();
        ASSERT_TRUE(fullLayout);
        auto layers = fullLayout->get<JsonArray>("layers");
        ASSERT_TRUE(layers);
        EXPECT_EQ((*layers)[1].get<JsonArray>("boundaries").value(), JsonArray{});
        EXPECT_EQ((*layers)[1].get<JsonArray>("cells").value().size(), 1);
        for (int x : {0, 50, 127}) {
            auto weighting = (*reloaded)->get_weighting(x, 64);
            ASSERT_FALSE(weighting.empty());
            EXPECT_EQ(weighting.front().region.get().blockBiomeIndex, 2);
        }
        auto unchanged = (*reloaded)->preview_expand_biome_region({0, 64}, 128);
        ASSERT_TRUE(unchanged);
        EXPECT_TRUE(unchanged->empty());
    });

const GameTestRegistration LAYOUT_SHARED_SEAM_RELOAD(
    "WorldLayoutTopology", "GeneratedSeamRegionExpandsIdenticallyAfterReload",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        constexpr std::uint64_t SEED = 0x9841;
        auto parameters = generate_terrestrial_world_parameters(root, "garden", "small", SEED);
        ASSERT_TRUE(parameters) << parameters.error().what();
        auto original = WorldLayout::build_terrestrial_layout(root, **parameters, SEED);
        ASSERT_TRUE(original) << original.error().what();
        auto stored = original->to_json();
        ASSERT_TRUE(stored) << stored.error().what();
        auto layers = stored->get<JsonArray>("layers");
        ASSERT_TRUE(layers);

        int worldWidth = static_cast<int>((*parameters)->worldSize[0]);
        std::size_t index = 0;
        int y = 0;
        int top = 0;
        int first = 0;
        int last = 0;
        constexpr int GROWTH = 8;
        for (; index < layers->size(); ++index) {
            auto const& layer = (*layers)[index];
            auto boundaries = layer.get<JsonArray>("boundaries");
            ASSERT_TRUE(boundaries);
            if (boundaries->empty())
                continue;
            first = boundaries->front().as<std::int64_t>().value();
            last = boundaries->back().as<std::int64_t>().value();
            y = layer.get<std::int64_t>("yStart").value();
            top = index + 1 < layers->size()
                      ? (*layers)[index + 1].get<std::int64_t>("yStart").value()
                      : static_cast<int>((*parameters)->worldSize[1]);
            if (first > 0 && last < worldWidth - 1 && last - first > GROWTH && top > y + 1)
                break;
        }
        ASSERT_LT(index, layers->size());
        ++y;
        int width = first + (worldWidth - last) + GROWTH;
        List<RectI> const expected{RectI{first, y - 1, first + GROWTH / 2, top},
                                   RectI{last - GROWTH / 2, y - 1, last, top}};
        for (int x : {-worldWidth, 2 * worldWidth - 1}) {
            SCOPED_TRACE(x);
            auto generated = *original;
            auto loaded = WorldLayout::create(root, *stored);
            ASSERT_TRUE(loaded) << loaded.error().what();
            auto beforeReloadedEdit = (*loaded)->to_json();
            ASSERT_TRUE(beforeReloadedEdit);
            for (auto& layout : {std::ref(generated), std::ref(**loaded)}) {
                auto preview = layout.get().preview_expand_biome_region({x, y}, width);
                ASSERT_TRUE(preview) << preview.error().what();
                EXPECT_EQ(*preview, expected);
                ASSERT_TRUE(layout.get().expand_biome_region({x, y}, width));
            }
            auto generatedStore = generated.to_json();
            auto loadedStore = (*loaded)->to_json();
            ASSERT_TRUE(generatedStore && loadedStore);
            auto generatedLayers = generatedStore->get("layers");
            ASSERT_TRUE(generatedLayers);
            // Biome catalogues contain sets: loading them need not retain JSON array order.
            // Both edits must produce identical layers and leave their own catalogue unchanged.
            auto expectedGenerated = stored->set("layers", *generatedLayers);
            auto expectedReloaded = beforeReloadedEdit->set("layers", *generatedLayers);
            ASSERT_TRUE(expectedGenerated && expectedReloaded);
            EXPECT_EQ(*generatedStore, *expectedGenerated);
            EXPECT_EQ(*loadedStore, *expectedReloaded);
            auto expandedLayers = loadedStore->get<JsonArray>("layers");
            ASSERT_TRUE(expandedLayers);
            auto expanded = (*expandedLayers)[index].get<JsonArray>("boundaries");
            ASSERT_TRUE(expanded && !expanded->empty());
            EXPECT_EQ(expanded->front().as<std::int64_t>().value(), first + GROWTH / 2);
            EXPECT_EQ(expanded->back().as<std::int64_t>().value(), last - GROWTH / 2);
            EXPECT_EQ((*loaded)->find_layer_and_cell(first + 1, y).second, 0);
            EXPECT_EQ((*loaded)->find_layer_and_cell(last - 1, y).second, expanded->size());
        }
    });

}  // namespace
