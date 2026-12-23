import star.json;
import star.json_codec;
import star.id_map;
import star.string;
import star.game_types;
import star.data_stream;
import star.io_device;
import star.byte_array;
import star.data_stream_devices;
import star.data_stream_extra;
import std;
import star.net_compatibility;
import star.set;
import star.ordered_map;
import star.casting;
import star.list;
import star.random;
import star.color;
import star.hash;
import star.asset_path;
import star.image;
import star.buffer;
import star.map;
import star.ref_ptr;
import star.logging;
import star.universe;
import star.uuid;
import star.damage_types;
import star.damage;
import star.damage_manager;
import star.poly;
import star.projectile;
import star.projectile_database;
import star.wiring;
import star.world_geometry;
import star.status_types;
import star.entity;
import star.entity_map;
import star.entity_registry;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.world_parameters;
import star.world_tiles;
import star.interaction_types;
import star.item_descriptor;
import star.tile_entity;
import star.plant;
import star.plant_drop;
import star.plant_database;
import star.world_storage;
import star.world_services;
import star.world_simulation;
import star.tile_modification;
import star.world;
import star.warping;
import star.player_types;
import star.player;
import star.player_inventory;
import star.player_factory;
import star.net_packets;
import star.entity_rendering;
import star.entity_rendering_types;
import star.world_client;
import star.world_client_state;
import star.world_server;
import star.world_template;
import star.universe_server;
import star.universe_client;
import star.message_types;
import star.root;
import star.game_test;
import star.test_universe;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.material_types;
import star.material_database;
import star.liquids_database;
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

#include "gtest/gtest.h"

import star.test_world_server;

using namespace Star;

namespace {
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

const GameTestRegistration BUILD_PERMISSION_TILE_PACKETS(
    "WorldServerTilePackets", "BuildDenialRefundsEditsAndCancelsPendingHarvest",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        Vec2I const block{1024, 1024}, empty{1025, 1024}, pool{1026, 1024};
        ASSERT_EQ(world.add_client(CLIENT, SpawnTargetPosition(Vec2F(block)), true), true);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT,
                                          {std::make_shared<WorldStartAcknowledgePacket>()}));
        ASSERT_TRUE(world.get_outgoing_packets(CLIENT));
        auto materials = root.content().get<MaterialDatabase>().value();
        auto dirt = materials->material_id("dirt").value();
        auto stone = materials->material_id("cobblestone").value();
        auto water = root.content().get<LiquidsDatabase>().value()->liquid_id("water").value();
        auto& tile = world.modify_server_tile(block).value().value().get();
        tile.foreground = tile.background = dirt;
        tile.update_collision(CollisionKind::Block);
        ASSERT_TRUE(world.set_liquid(pool, water, 1, 1));
        auto hit = blockish_hit(materials->material_damage_parameters(dirt).value(), 2);
        auto damage =
            std::make_shared<DamageTileGroupPacket>(List<Vec2I>{block}, TileLayer::Foreground,
                                                    Vec2F(block), hit, std::nullopt);
        ASSERT_TRUE(world.handle_incoming_packets(CLIENT, {damage}));
        ASSERT_TRUE(tile.foregroundDamage.dead());
        world.set_connection_has_permission(CLIENT, WorldPermissionType::Build, false);
        ASSERT_TRUE(WorldServerTestAccess::recover_blocks(world, 0.01f));
        EXPECT_TRUE(tile.foregroundDamage.healthy());
        EXPECT_EQ(tile.foreground, dirt);
        EXPECT_TRUE(world.entity_ids().empty());

        PlaceMaterial const rock{TileLayer::Background, stone, 37};
        TileModificationList const edits{{empty, rock}, {pool, PlaceLiquid{water, 0.25f}}};
        auto modify = std::make_shared<ModifyTileListPacket>(edits, true);
        auto replace =
            std::make_shared<ReplaceTileListPacket>(TileModificationList{{block, rock}}, hit, true);
        auto collect = std::make_shared<CollectLiquidPacket>(List<Vec2I>{pool}, water);
        auto property =
            std::make_shared<UpdateWorldPropertiesPacket>(JsonObject{{"building", true}});
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT, {modify, replace, collect, damage, property,
                                                   std::make_shared<PingPacket>(73)}));
        auto replies = world.get_outgoing_packets(CLIENT);
        ASSERT_TRUE(replies);
        List<std::shared_ptr<TileModificationFailurePacket>> refunds;
        bool pong = false;
        for (auto const& packet : *replies) {
            if (auto failure = as<TileModificationFailurePacket>(packet))
                refunds.push_back(failure);
            if (auto reply = as<PongPacket>(packet))
                pong = reply->time == 73;
            EXPECT_FALSE(as<GiveItemPacket>(packet));
            EXPECT_FALSE(as<UpdateWorldPropertiesPacket>(packet));
        }
        ASSERT_TRUE(pong);
        ASSERT_EQ(refunds.size(), 2u);
        ASSERT_EQ(refunds[0]->modifications.size(), 2u);
        EXPECT_EQ(refunds[0]->modifications[0].first, empty);
        EXPECT_EQ(std::get<PlaceMaterial>(refunds[0]->modifications[0].second).material, stone);
        EXPECT_EQ(refunds[0]->modifications[1].first, pool);
        EXPECT_EQ(std::get<PlaceLiquid>(refunds[0]->modifications[1].second).liquid, water);
        ASSERT_EQ(refunds[1]->modifications.size(), 1u);
        EXPECT_EQ(refunds[1]->modifications.front().first, block);
        EXPECT_EQ(std::get<PlaceMaterial>(refunds[1]->modifications.front().second).layer,
                  TileLayer::Background);

        {
            OperationScope actor(world, world.connection_origin(CLIENT));
            EXPECT_EQ(world.force_modify_tile(empty, rock, true), false);
            EXPECT_EQ(world.replace_tile(block, rock, hit), false);
            EXPECT_FALSE(world.modify_server_tile(block).value());
            ASSERT_TRUE(world.set_liquid(pool, EMPTY_LIQUID_ID, 0, 0));
            ASSERT_TRUE(world.set_property("building", true));
        }
        EXPECT_EQ(world.material(empty, TileLayer::Background), EMPTY_MATERIAL_ID);
        EXPECT_EQ(tile.background, dirt);
        EXPECT_TRUE(tile.foregroundDamage.healthy());
        EXPECT_FLOAT_EQ(world.liquid_level(pool).level, 1.0f);
        EXPECT_EQ(world.get_property("building"), Json());
        EXPECT_TRUE(world.entity_ids().empty());

        world.set_connection_has_permission(CLIENT, WorldPermissionType::Build, true);
        ASSERT_TRUE(world.handle_incoming_packets(CLIENT, {modify, replace, property}));
        EXPECT_EQ(world.material(empty, TileLayer::Background), stone);
        EXPECT_EQ(tile.background, stone);
        EXPECT_EQ(world.get_property("building"), Json(true));
    });

const GameTestRegistration BUILD_PERMISSION_ENTITY_PACKETS(
    "WorldServerTilePackets", "BuildProtectsPlacedObjectsFromWiresSpawnsAndDamage",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        NetCompatibilityRules const rules(OPEN_PROTOCOL_VERSION);
        Vec2I const left{1018, 1024}, right{1024, 1024}, vacant{1030, 1024};
        ASSERT_EQ(world.add_client(CLIENT, SpawnTargetPosition(Vec2F(right)), true, false, rules),
                  true);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT,
                                          {std::make_shared<WorldStartAcknowledgePacket>()}));
        for (int x = 1015; x < 1035; ++x) {
            auto& floor = world.modify_server_tile({x, 1023}).value().value().get();
            floor.foreground = STRUCTURE_MATERIAL_ID;
            floor.update_collision(CollisionKind::Block);
        }
        auto objects = root.content().get<ObjectDatabase>().value();
        auto config = std::make_shared<ObjectConfig>(*objects->get_config("woodenchair").value());
        config->smashable = true;
        config->unbreakable = false;
        config->health = 1;
        config->damageTeam = EntityDamageTeam(TeamType::Environment);
        JsonObject const nodes{{"inputNodes", JsonArray{JsonArray{0, 0}}},
                               {"outputNodes", JsonArray{JsonArray{0, 0}}}};
        auto source = Object::create(root, config, nodes).value();
        auto target = Object::create(root, config, nodes).value();
        ASSERT_TRUE(source->set_tile_position(left));
        ASSERT_TRUE(target->set_tile_position(right));
        ASSERT_TRUE(world.add_entity(source));
        ASSERT_TRUE(world.add_entity(target));
        auto placement =
            objects->create_for_placement(world, "woodenchair", vacant, Direction::Left).value();
        ASSERT_TRUE(placement);
        auto id = connection_entity_space(CLIENT).value().first;
        auto store = placement->net_store(rules).value();
        auto state = placement->write_net_state(0, rules).value().first;
        auto spawn = std::make_shared<SpawnEntityPacket>(EntityType::Object, store, state);
        auto create = std::make_shared<EntityCreatePacket>(EntityType::Object, std::move(store),
                                                           std::move(state), id);
        auto destroy =
            std::make_shared<EntityDestroyPacket>(target->entity_id(), ByteArray{}, true);
        auto connect =
            std::make_shared<ConnectWirePacket>(WireConnection{left, 0}, WireConnection{right, 0});
        WireNode const input{WireDirection::Input, 0};
        auto disconnect = std::make_shared<DisconnectAllWiresPacket>(right, input);
        DamageRequest hit{HitType::Hit, DamageType::Damage, 10, {}, id, "test-hit", {}};
        auto damage = std::make_shared<DamageRequestPacket>(
            RemoteDamageRequest{id, source->entity_id(), hit});

        world.set_connection_has_permission(CLIENT, WorldPermissionType::Build, false);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT, {spawn, create, destroy, connect, damage}));
        EXPECT_FALSE(world.entity(id));
        EXPECT_EQ(world.entity(target->entity_id()), target);
        EXPECT_EQ(source->should_destroy(), false);
        EXPECT_EQ(target->node_connected(input), false);
        {
            OperationScope actor(world, world.connection_origin(CLIENT));
            ASSERT_TRUE(world.add_entity(placement));
            ASSERT_TRUE(world.remove_entity(target->entity_id(), true));
        }
        EXPECT_FALSE(placement->in_world());
        EXPECT_TRUE(target->in_world());
        ASSERT_EQ(world.entity_ids().size(), 2u);
        ASSERT_TRUE(world.wire(left, 0, right, 0));
        ASSERT_EQ(target->node_connected(input), true);
        ASSERT_TRUE(world.handle_incoming_packets(CLIENT, {disconnect}));
        EXPECT_EQ(target->node_connected(input), true);

        // A client-triggered, server-master projectile uses local combat dispatch,
        // not a DamageRequest packet. Its first denied hit must not consume cooldown.
        auto catalog = root.content().get<ProjectileDatabase>().value();
        auto shot = catalog
                        ->create_projectile("grenade", JsonObject{{"power", 10},
                                                                  {"damageType", "Damage"},
                                                                  {"piercing", true},
                                                                  {"scripts", JsonArray{}},
                                                                  {"onlyHitTerrain", false}})
                        .value();
        shot->set_initial_position(target->hit_poly().value().value().center());
        shot->set_initial_velocity({});
        shot->set_damage_team(EntityDamageTeam(TeamType::Friendly));
        {
            OperationScope actor(world, world.connection_origin(CLIENT));
            ASSERT_TRUE(world.add_entity(shot));
        }
        DamageManager combat(world, *WorldServerTestAccess::entity_map(world),
                             SERVER_CONNECTION_ID);
        ASSERT_TRUE(combat.update(0));
        ASSERT_EQ(target->should_destroy(), false);
        world.set_connection_has_permission(CLIENT, WorldPermissionType::Build, true);
        ASSERT_TRUE(combat.update(0));
        EXPECT_EQ(target->should_destroy(), true);
        ASSERT_TRUE(world.handle_incoming_packets(CLIENT, {disconnect, damage, spawn}));
        EXPECT_EQ(target->node_connected(input), false);
        EXPECT_EQ(source->should_destroy(), true);
        EXPECT_FALSE(world.at_tile<Object>(vacant).value().empty());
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

const GameTestRegistration ROOTED_PLANT_RELOCATION(
    "TileFootprint", "PlantRootsFollowRelocationAndDetachedStorageCleanup", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = plant_felling_test_root(fixture, *directory);
        ASSERT_TRUE(root);
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI(1008, 1008, 1040, 1040)));
        auto dirt = (*root)->content().get<MaterialDatabase>().value()->material_id("dirt");
        ASSERT_TRUE(dirt);
        Vec2I const a{1024, 1024}, b{1030, 1024}, below{0, -1};
        for (auto origin : {a, b}) {
            auto& support = world.modify_server_tile(origin + below).value().value().get();
            support.foreground = *dirt;
            support.update_collision(CollisionKind::Block);
        }
        auto plant = create_felling_plant(**root, a, false, {plant_felling_piece({0, 0}, 0, true)});
        ASSERT_TRUE(plant);
        auto& map = *WorldServerTestAccess::entity_map(world);
        auto id = map.reserve_entity_id();
        ASSERT_TRUE(id);
        ASSERT_TRUE((*plant)->init(world, *id, EntityMode::Master));
        auto cleanup = make_scope_exit([&] {
            map.remove_entity(*id);
            EXPECT_TRUE((*plant)->uninit());
        });
        // Storage publishes before indexing and retires before clearing tiles.
        ASSERT_TRUE(world.update_tile_entity_tiles(**plant, false, false));
        auto source = [&](Vec2I pos) {
            return world.get_server_tile(pos + below).value().get().rootSource;
        };
        ASSERT_EQ(source(a), a);
        ASSERT_TRUE(map.add_entity(*plant));
        ASSERT_TRUE(world.update_tile_entity_tiles(**plant));
        auto handle = map.handle(*id);
        auto activity = map.registry().get<TileEntity::Activity>(handle);
        ASSERT_TRUE(activity);
        EXPECT_FALSE(activity->get().pending());
        ASSERT_TRUE((*plant)->set_tile_position(b));
        EXPECT_TRUE(activity->get().pending());
        ASSERT_TRUE(world.update_tile_entity_tiles(**plant));
        EXPECT_FALSE(source(a));
        EXPECT_EQ(source(b), b);
        ASSERT_TRUE(map.remove_entity(handle));
        EXPECT_FALSE(map.registry().get<TileEntity::Activity>(handle));
        ASSERT_TRUE(world.update_tile_entity_tiles(**plant, true, false));
        EXPECT_FALSE(source(b));
    });

const GameTestRegistration ROOTED_TILE_DAMAGE_BATCH(
    "WorldServerTileDamage", "RootHitReachesUnlistedOriginAcrossWrappedDuplicates",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        ASSERT_EQ(world.add_client(CLIENT, SpawnTargetPosition(source), true), true);
        auto actor = world.connection_origin(CLIENT);
        {
            OperationScope background(world, actor);
            ASSERT_EQ(world.damage_tiles({destroyed}, TileLayer::Background, source,
                                         blockish_hit(back->get(), 2.0f)),
                      TileDamageResult::Normal);
        }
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
        EXPECT_EQ(frontDrop->operation_origin(), OperationOrigin{});
        EXPECT_EQ(backDrop->operation_origin(), actor);
        EXPECT_EQ(world.operation_origin(), OperationOrigin{});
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = tile_swap_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({1022, 1022}, {6, 6})));
        auto capacity = limit_entity_ids(world, 500, 500);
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = plant_felling_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI::with_size({-4, 1018}, {16, 28})));

        // Use native ID exhaustion, not a stubbed addEntity: the standing tree and
        // two blockers occupy three of four slots, so the second drop is rejected.
        auto capacity = limit_entity_ids(world, 500, 503);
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
