import star.json;
import star.json_codec;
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
import star.net_compatibility;
import star.set;
import star.ordered_map;
import star.casting;
import star.type_identity;
import star.list;
import star.random;
import star.color;
import star.hash;
import star.image;
import star.buffer;
import star.map;
import star.ref_ptr;
import star.logging;
import star.lua;
import star.lua_root;
import star.universe;
import star.celestial_coordinate;
import star.uuid;
import star.damage_types;
import star.world_geometry;
import star.entity;
import star.entity_map;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.world_parameters;
import star.world_tiles;
import star.interaction_types;
import star.interactive_entity;
import star.projectile;
import star.projectile_database;
import star.item_descriptor;
import star.tile_entity;
import star.world_storage;
import star.world_services;
import star.world_scripts;
import star.tile_modification;
import star.world;
import star.warping;
import star.player_types;
import star.player;
import star.player_inventory;
import star.status_controller;
import star.net_packet_socket;
import star.player_factory;
import star.net_packets;
import star.world_structure;
import star.lua_components;
import star.world_client_state;
import star.world_client;
import star.world_server;
import star.world_server_thread;
import star.world_template;
import star.universe_server;
import star.universe_client;
import star.message_types;
import star.configuration;
import star.root;
import star.game_test;
import star.test_universe;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.material_types;
import star.material_database;
import star.item;
import star.item_database;
import star.rect;
import star.object;
import star.object_database;
import star.format;
import star.game_timers;
import star.time;

#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

import star.test_world_server;

using namespace Star;

namespace {
// Exercise Player's actual net_store failure (no identity) on the same live
// instance. There is intentionally no public API to clear a player's UUID.
struct EntityIdentityFixture : Entity {
    static void assign(Entity& entity, std::optional<String> id) {
        std::invoke(&EntityIdentityFixture::set_unique_id, entity, std::move(id));
    }
};

class OperationProbe final : public InteractiveEntity {
public:
    explicit OperationProbe(WorldServer& server) : Entity(server.root()), server(server) {}

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<OperationProbe, InteractiveEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<OperationProbe>();
    }
    EntityType entity_type() const override {
        return EntityType::Stagehand;
    }
    Vec2F position() const override {
        return {1024, 1024};
    }
    RectF meta_bound_box() const override {
        return RectF::with_size({}, {1, 1});
    }
    MessageResponseResult receive_message(ConnectionId, String const&, JsonArray const&) override {
        received.push_back(server.operation_origin());
        return std::optional<ChainableJsonMessageResponse>(Json(true));
    }
    std::expected<InteractAction, StarException> interact(InteractRequest const&) override {
        received.push_back(server.operation_origin());
        return InteractAction{};
    }

    WorldServer& server;
    std::vector<OperationOrigin> received;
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

}  // namespace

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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

const GameTestRegistration WORLD_REPLICA_CLOSE(
    "WorldServerJoin", "ForcedPagingLeavesReplicasForDirectWorldClose", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        Vec2F const position{1024, 1024};
        ASSERT_EQ(world.add_client(CLIENT, SpawnTargetPosition(position), true), true);
        auto player = root.content().get<PlayerFactory>().value()->create().value();
        ASSERT_TRUE(player->finalize_creation());
        ASSERT_TRUE(player->move_to(position));
        auto id = connection_entity_space(CLIENT).value().first;
        auto create =
            std::make_shared<EntityCreatePacket>(EntityType::Player, player->net_store({}).value(),
                                                 player->write_net_state(0, {}).value().first, id);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT, {std::make_shared<WorldStartAcknowledgePacket>(),
                                                   create}));
        auto replica = world.entity(id);
        ASSERT_TRUE(replica && replica->is_slave());
        auto& storage = WorldServerTestAccess::world_storage(world);
        auto sector = storage.sector_for_position(Vec2I(replica->position()));
        ASSERT_TRUE(sector);
        ASSERT_TRUE(storage.load_sector(*sector));
        ASSERT_TRUE(world.unload_all(true));
        EXPECT_TRUE(storage.tile_array()->is_sector_loaded(*sector));
        EXPECT_EQ(world.entity(id), replica);
        EXPECT_TRUE(replica->in_world());
        ASSERT_TRUE(world.close());
        EXPECT_FALSE(replica->in_world());
        EXPECT_FALSE(world.has_client(CLIENT));
        EXPECT_FALSE(world.entity(id));
        ASSERT_TRUE(world.close());
    });

const GameTestRegistration WORLD_REENTRANT_UNLOAD(
    "WorldStorageLifecycle", "UninitCannotRetireANewRegistrationOfTheSameObject",
    [](GameTest& fixture) {
        // Whichever entity unloads first re-registers its neighbour with the
        // same ID and address. Only the new registration requests keep-alive.
        struct Neighbour final : Entity {
            explicit Neighbour(WorldServer& server) : Entity(server.root()), server(server) {}
            EntityType entity_type() const override {
                return EntityType::Stagehand;
            }
            Vec2F position() const override {
                return {1026, 1026};
            }
            RectF meta_bound_box() const override {
                return RectF::with_size({}, {1, 1});
            }
            std::expected<void, StarException> uninit() override {
                ++exits;
                if (auto other = neighbour.lock(); other && server.entity(other->entity_id())) {
                    auto id = other->entity_id();
                    if (auto removed = server.remove_entity(id, false); !removed)
                        return removed;
                    other->set_keep_alive(true);
                    if (auto added = server.add_entity(other, id); !added)
                        return added;
                }
                return Entity::uninit();
            }
            WorldServer& server;
            std::weak_ptr<Neighbour> neighbour;
            unsigned exits = 0;
        };
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto first = std::make_shared<Neighbour>(world);
        auto second = std::make_shared<Neighbour>(world);
        first->neighbour = second;
        second->neighbour = first;
        auto& storage = WorldServerTestAccess::world_storage(world);
        auto sector = storage.sector_for_position(Vec2I(first->position()));
        ASSERT_TRUE(sector);
        ASSERT_TRUE(storage.load_sector(*sector));
        ASSERT_TRUE(world.add_entity(first));
        ASSERT_TRUE(world.add_entity(second));
        ASSERT_TRUE(world.unload_all(false));
        EXPECT_EQ(first->exits, 1u);
        EXPECT_EQ(second->exits, 1u);
        ASSERT_NE(first->in_world(), second->in_world());
        auto survivor = first->in_world() ? first : second;
        EXPECT_EQ(world.entity(survivor->entity_id()), survivor);
        ASSERT_TRUE(world.close());
        EXPECT_EQ(survivor->exits, 2u);
    });

const GameTestRegistration PACKET_OPERATION_ORIGIN(
    "WorldServerJoin", "PacketOriginsFollowOwnedActorsAndExpireWithTheAdmission",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto probe = std::make_shared<OperationProbe>(world);
        auto close = make_scope_exit([&] {
            if (probe->in_world())
                EXPECT_TRUE(world.remove_entity(probe->entity_id(), false));
            for (auto client : world.client_ids())
                EXPECT_TRUE(world.remove_client(client));
            EXPECT_TRUE(world.close());
        });
        constexpr ConnectionId OWNER = MIN_CLIENT_CONNECTION_ID, OTHER = OWNER + 1;
        SpawnTarget const spawn = SpawnTargetPosition(probe->position());
        auto join = [&](ConnectionId client) {
            ASSERT_EQ(world.add_client(client, spawn, true), true);
            ASSERT_TRUE(
                world.handle_incoming_packets(client,
                                              {std::make_shared<WorldStartAcknowledgePacket>()}));
        };
        ASSERT_NO_FATAL_FAILURE(join(OWNER));
        ASSERT_NO_FATAL_FAILURE(join(OTHER));
        auto const admission = world.connection_origin(OWNER);
        ASSERT_EQ(admission.connection(), OWNER);
        EXPECT_EQ(admission.player(), NULL_ENTITY_ID);

        auto const first = connection_entity_space(OWNER).value().first;
        auto const second = first + 1;
        auto const foreign = connection_entity_space(OTHER).value().first;
        auto players = root.content().get<PlayerFactory>().value();
        auto publishPlayer = [&](ConnectionId owner, EntityId id) {
            auto player = players->create().value();
            ASSERT_TRUE(player->finalize_creation());
            auto packet =
                std::make_shared<EntityCreatePacket>(EntityType::Player,
                                                     player->net_store({}).value(),
                                                     player->write_net_state(0, {}).value().first,
                                                     id);
            ASSERT_TRUE(world.handle_incoming_packets(owner, {packet}));
            auto replica = as<Player>(world.entity(id));
            ASSERT_TRUE(replica && replica->is_slave());
            EXPECT_EQ(world.origin_player(replica->operation_origin()), id);
        };
        ASSERT_NO_FATAL_FAILURE(publishPlayer(OWNER, first));
        ASSERT_NO_FATAL_FAILURE(publishPlayer(OWNER, second));
        ASSERT_NO_FATAL_FAILURE(publishPlayer(OTHER, foreign));
        auto const original = world.entity(first)->operation_origin();
        auto const alternate = world.entity(second)->operation_origin();
        auto const outsider = world.entity(foreign)->operation_origin();
        {
            OperationScope creation(world, outsider);
            ASSERT_TRUE(world.add_entity(probe));
        }
        EXPECT_EQ(probe->operation_origin(), outsider);
        ASSERT_TRUE(world.send_entity_message(probe->entity_id(), "record"));

        auto state = WorldClientState::create(root).value();
        state->set_window(RectI::with_size({1016, 1016}, {16, 16}));
        auto select = [&](EntityId id) {
            state->set_player(id);
            return std::make_shared<WorldClientStateUpdatePacket>(state->write_delta().value());
        };
        auto message = [&] {
            auto packet = std::make_shared<EntityMessagePacket>(probe->entity_id(), "record",
                                                                JsonArray{}, Uuid(root.random()));
            packet->fromConnection = OTHER;
            return packet;
        };
        auto interact = [&](EntityId id) {
            return std::make_shared<EntityInteractPacket>(InteractRequest{id, probe->position(),
                                                                          probe->entity_id(),
                                                                          probe->position()},
                                                          Uuid(root.random()));
        };
        {
            OperationScope outer(world, outsider);
            auto delivered =
                world.handle_incoming_packets(OWNER, {select(first), message(), interact(second),
                                                      interact(foreign), select(foreign), message(),
                                                      select(second), message()});
            ASSERT_TRUE(delivered) << delivered.error().what();
            EXPECT_EQ(world.operation_origin(), outsider);
        }
        EXPECT_EQ(world.operation_origin(), OperationOrigin{});
        EXPECT_EQ(probe->received, (std::vector<OperationOrigin>{{},
                                                                 original,
                                                                 alternate,
                                                                 admission,
                                                                 admission,
                                                                 alternate}));

        auto script = std::make_shared<WorldServer::ScriptComponent>(root);
        WorldServerTestAccess::install_join_script(world, script);
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("record", [&world, probe] {
            probe->received.push_back(world.operation_origin());
            return true;
        }));
        ASSERT_TRUE(script->add_callbacks("probe", std::move(callbacks)));
        ASSERT_TRUE(script->init(world));
        ASSERT_TRUE(
            script->eval("message.setHandler('record', function() return probe.record() end)"));
        ASSERT_TRUE(world.receive_message(OWNER, "record", {}));
        EXPECT_EQ(probe->received.back(), alternate);

        // The actual shooter can be an unfocused character, but a foreign
        // shooter is only gameplay data, even for a server-master spawn.
        auto projectiles = root.content().get<ProjectileDatabase>().value();
        auto shot = [&](EntityId source) {
            auto projectile = projectiles->create_projectile("grenade", JsonObject{}).value();
            projectile->set_initial_position(probe->position());
            projectile->set_initial_velocity({});
            projectile->set_source_entity(source, false);
            return projectile;
        };
        auto owned = shot(first);
        auto forged = shot(foreign);
        auto slave =
            std::make_shared<EntityCreatePacket>(EntityType::Projectile,
                                                 owned->net_store({}).value(),
                                                 owned->write_net_state(0, {}).value().first,
                                                 first + 2);
        auto master =
            std::make_shared<SpawnEntityPacket>(EntityType::Projectile,
                                                forged->net_store({}).value(),
                                                forged->write_net_state(0, {}).value().first);
        ASSERT_TRUE(world.handle_incoming_packets(OWNER, {slave, master}));
        auto replica = as<Projectile>(world.entity(slave->entityId));
        ASSERT_TRUE(replica && replica->is_slave());
        EXPECT_EQ(replica->operation_origin(), original);
        std::shared_ptr<Projectile> spawned;
        ASSERT_TRUE(world.for_all_entities(
            [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                if (auto projectile = as<Projectile>(entity); projectile && projectile->is_master())
                    spawned = std::move(projectile);
                return {};
            }));
        ASSERT_TRUE(spawned);
        EXPECT_EQ(spawned->source_entity(), foreign);
        EXPECT_EQ(spawned->operation_origin(), admission);

        ASSERT_TRUE(world.remove_entity(first, false));
        ASSERT_NO_FATAL_FAILURE(publishPlayer(OWNER, first));
        EXPECT_TRUE(world.origin_active(original));
        EXPECT_EQ(world.origin_player(original), NULL_ENTITY_ID);
        EXPECT_NE(world.entity(first)->operation_origin(), original);
        ASSERT_TRUE(world.remove_client(OWNER));
        EXPECT_FALSE(world.origin_active(alternate));
        EXPECT_FALSE(world.origin_active(spawned->operation_origin()));
        EXPECT_EQ(world.connection_origin(OWNER), OperationOrigin{});
        ASSERT_TRUE(world.receive_message(OWNER, "record", {}));
        EXPECT_EQ(probe->received.back().connection(), OWNER);
        EXPECT_FALSE(world.origin_active(probe->received.back()));
        ASSERT_NO_FATAL_FAILURE(join(OWNER));
        ASSERT_NO_FATAL_FAILURE(publishPlayer(OWNER, second));
        {
            OperationScope delayed(world, alternate);
            ASSERT_TRUE(world.receive_message(OWNER, "record", {}));
            EXPECT_EQ(probe->received.back(), alternate);
        }
        EXPECT_FALSE(world.origin_active(alternate));
        EXPECT_FALSE(world.origin_active(spawned->operation_origin()));
        EXPECT_EQ(world.origin_player(alternate), NULL_ENTITY_ID);
        EXPECT_TRUE(world.origin_active(outsider));
    });

const GameTestRegistration WORLD_PERMISSION_ADMISSION(
    "WorldServerJoin", "PermissionsStartInLuaAndFollowBothWorldRoutes", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto script = std::make_shared<WorldServer::ScriptComponent>(fixture.root());
        WorldServerTestAccess::install_join_script(world, script);
        ASSERT_TRUE(script->init(world));
        ASSERT_TRUE(script->eval(R"LUA(
          function addClient(id)
            if id == 1 and not configured then
              configured = true
              world.setConnectionHasPermission(id, "Container", false)
              world.setConnectionHasPermission(id, "Build", false)
            end
          end
        )LUA"));
        constexpr ConnectionId MAIN = 1, SUB = main_to_sub_world_connection_id(MAIN);
        SpawnTarget const spawn = SpawnTargetPosition(Vec2F{1024, 1024});
        constexpr auto BUILD = WorldPermissionType::Build;
        constexpr auto INTERACT = WorldPermissionType::Interact;
        constexpr auto CONTAINER = WorldPermissionType::Containers;
        auto rules = NetCompatibilityRules(20u);
        ASSERT_EQ(world.add_client(MAIN, spawn, false, false, rules), true);
        auto initial = world.get_outgoing_packets(MAIN).value();
        ASSERT_EQ(initial.size(), 2u);
        auto start = as<WorldStartPacket>(initial.front());
        ASSERT_TRUE(start);
        EXPECT_FALSE(start->permissions.build);
        EXPECT_TRUE(start->permissions.interact);
        EXPECT_FALSE(start->permissions.containers);
        EXPECT_FALSE(world.connection_has_permission(SUB, BUILD));

        ASSERT_EQ(world.add_client(SUB, spawn, false, false, rules, MIN_CLIENT_SUB_WORLD_ID), true);
        auto subPackets = [&] {
            auto packets = world.get_outgoing_packets(SUB).value();
            return as<ClientSubWorldPackets>(packets.front())->packets;
        };
        auto begin = subPackets();
        auto subStart = as<WorldStartPacket>(begin.front());
        ASSERT_TRUE(subStart);
        EXPECT_FALSE(subStart->permissions.build);
        EXPECT_FALSE(subStart->permissions.containers);
        world.set_connection_has_permission(SUB, CONTAINER, true);
        world.set_connection_has_permission(MAIN, CONTAINER, true);
        world.set_connection_has_permission(SUB, INTERACT, false);
        EXPECT_FALSE(world.connection_has_permission(MAIN, CONTAINER));
        world.set_connection_has_permission(MAIN, BUILD, true);
        EXPECT_TRUE(world.connection_has_permission(SUB, INTERACT));
        EXPECT_TRUE(world.connection_has_permission(MAIN, CONTAINER));
        auto check = [&](auto const& packets) {
            ASSERT_EQ(packets.size(), 3u);
            constexpr std::array EXPECTED{CONTAINER, INTERACT, BUILD};
            for (std::size_t i = 0; i < EXPECTED.size(); ++i) {
                auto update = as<WorldPermissionsUpdate>(packets[i]);
                ASSERT_TRUE(update);
                EXPECT_EQ(update->permission, EXPECTED[i]);
                EXPECT_EQ(update->hasPermission, i != 1);
            }
        };
        check(world.get_outgoing_packets(MAIN).value());
        check(subPackets());
        EXPECT_FALSE(start->permissions.build);
        EXPECT_FALSE(subStart->permissions.build);
        world.set_connection_has_permission(MAIN, BUILD, false);
        auto retired = world.connection_origin(MAIN);
        ASSERT_TRUE(world.remove_client(MAIN));
        EXPECT_FALSE(world.connection_has_permission(MAIN, BUILD));
        ASSERT_TRUE(world.remove_client(SUB));
        world.set_connection_has_permission(MAIN, BUILD, false);
        ASSERT_EQ(world.add_client(MAIN, spawn, false, false, rules), true);
        EXPECT_TRUE(world.connection_has_permission(MAIN, BUILD));
        {
            OperationScope stale(world, retired);
            EXPECT_FALSE(world.has_world_permission(BUILD));
            world.set_connection_has_permission(MAIN, BUILD, false);
        }
        EXPECT_TRUE(world.connection_has_permission(MAIN, BUILD));
        ASSERT_EQ(world.add_client(2, spawn, false, true, rules), true);
        world.set_connection_has_permission(2, BUILD, false);
        EXPECT_TRUE(world.connection_has_permission(2, BUILD));
        EXPECT_TRUE(world.connection_has_permission(SERVER_CONNECTION_ID, BUILD));
    });

const GameTestRegistration WORLD_PERMISSION_LEGACY(
    "WorldServerJoin", "LegacyBuildMaskNeverClearsRealProtection", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        constexpr auto BUILD = WorldPermissionType::Build;
        SpawnTarget const spawn = SpawnTargetPosition(Vec2F{1024, 1024});
        for (unsigned version : {0u, 19u}) {
            SCOPED_TRACE(version);
            ASSERT_TRUE(world.set_tile_protection(DungeonId{7}, true));
            ASSERT_EQ(world.add_client(1, spawn, false, false, NetCompatibilityRules(version)),
                      true);
            world.set_connection_has_permission(1, BUILD, false);
            auto initial = world.get_outgoing_packets(1).value();
            ASSERT_EQ(initial.size(), 2u);
            auto start = as<WorldStartPacket>(initial[0]);
            ASSERT_TRUE(start);
            EXPECT_TRUE(start->protectedDungeonIds.contains(NO_DUNGEON_ID));
            EXPECT_TRUE(start->protectedDungeonIds.contains(7));
            EXPECT_FALSE(world.get_tile_protection(NO_DUNGEON_ID));
            ASSERT_TRUE(world.set_tile_protection(DungeonId{7}, false));
            ASSERT_TRUE(world.set_tile_protection(List<DungeonId>{3, 42}, true));
            auto updates = world.get_outgoing_packets(1).value();
            ASSERT_EQ(updates.size(), 1u);
            ASSERT_TRUE(as<UpdateTileProtectionPacket>(updates[0]));
            EXPECT_EQ(as<UpdateTileProtectionPacket>(updates[0])->dungeonId, 42);
            world.set_connection_has_permission(1, BUILD, true);
            auto granted = world.get_outgoing_packets(1).value();
            bool restored = false;
            for (auto const& packet : granted) {
                auto update = as<UpdateTileProtectionPacket>(packet);
                ASSERT_TRUE(update);
                EXPECT_FALSE(update->isProtected);
                EXPECT_NE(update->dungeonId, 3);
                restored |= update->dungeonId == 7;
            }
            EXPECT_TRUE(restored);
            world.set_connection_has_permission(1, BUILD, false);
            auto revoked = world.get_outgoing_packets(1).value();
            ASSERT_FALSE(revoked.empty());
            for (auto const& packet : revoked) {
                auto update = as<UpdateTileProtectionPacket>(packet);
                ASSERT_TRUE(update);
                EXPECT_TRUE(update->isProtected);
            }
            ASSERT_TRUE(world.remove_client(1));
            ASSERT_TRUE(world.set_tile_protection(List<DungeonId>{3, 42}, false));
        }
    });

const GameTestRegistration WORLD_PERMISSION_INTERACT(
    "WorldServerJoin", "RestrictedPacketsAndDelayedMessagesCheckBothLiveOrigins",
    [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created);
        auto& world = **created;
        auto probe = std::make_shared<OperationProbe>(world);
        auto close = make_scope_exit([&] {
            if (probe->in_world())
                EXPECT_TRUE(world.remove_entity(probe->entity_id(), false));
            EXPECT_TRUE(world.close());
        });
        constexpr auto BUILD = WorldPermissionType::Build;
        constexpr auto INTERACT = WorldPermissionType::Interact;
        SpawnTarget const spawn = SpawnTargetPosition(probe->position());
        for (ConnectionId id : {1, 2}) {
            ASSERT_EQ(world.add_client(id, spawn, false), true);
            ASSERT_TRUE(
                world.handle_incoming_packets(id,
                                              {std::make_shared<WorldStartAcknowledgePacket>()}));
        }
        auto sender = world.connection_origin(1);
        {
            OperationScope owner(world, world.connection_origin(2));
            ASSERT_TRUE(world.add_entity(probe));
        }
        auto message =
            std::make_shared<EntityMessagePacket>(probe->entity_id(), "record", JsonArray{},
                                                  Uuid(fixture.root().random()));
        message->fromConnection = SERVER_CONNECTION_ID;
        auto interact =
            std::make_shared<EntityInteractPacket>(InteractRequest{-1, probe->position(),
                                                                   probe->entity_id(),
                                                                   probe->position()},
                                                   Uuid(fixture.root().random()));
        bool refused = false;
        {
            OperationScope scope(world, sender);
            world.timer(0, [&](World& owner) -> std::expected<void, StarException> {
                auto response = owner.send_entity_message(probe->entity_id(), "record", {});
                if (!response)
                    return std::unexpected(std::move(response.error()));
                refused = response->failed().value();
                return {};
            });
        }
        world.set_connection_has_permission(1, INTERACT, false);
        EXPECT_TRUE(world.connection_has_permission(1, INTERACT));
        world.set_connection_has_permission(1, BUILD, false);
        ASSERT_TRUE(world.get_outgoing_packets(1));
        ASSERT_TRUE(world.handle_incoming_packets(1, {message, interact}));
        auto replies = world.get_outgoing_packets(1).value();
        ASSERT_EQ(replies.size(), 2u);
        auto denial = as<EntityMessageResponsePacket>(replies[0]);
        ASSERT_TRUE(denial && !denial->response);
        EXPECT_EQ(denial->uuid, message->uuid);
        auto action = as<EntityInteractResultPacket>(replies[1]);
        ASSERT_TRUE(action);
        EXPECT_EQ(action->requestId, interact->requestId);
        EXPECT_EQ(action->action.type, InteractActionType::None);
        ASSERT_TRUE(world.update(1.0f / 60.0f));
        EXPECT_TRUE(refused);
        EXPECT_TRUE(probe->received.empty());
        world.set_connection_has_permission(2, BUILD, false);
        world.set_connection_has_permission(2, INTERACT, false);
        ASSERT_TRUE(world.handle_incoming_packets(1, {message, interact}));
        EXPECT_EQ(probe->received, (std::vector<OperationOrigin>{sender, sender}));
        ASSERT_TRUE(world.remove_client(2));
        ASSERT_TRUE(world.handle_incoming_packets(1, {message, interact}));
        EXPECT_EQ(probe->received.size(), 2u);
        world.set_connection_has_permission(1, INTERACT, true);
        ASSERT_TRUE(world.handle_incoming_packets(1, {message, interact}));
        EXPECT_EQ(probe->received.size(), 4u);
    });

const GameTestRegistration PLAYER_SYNC_ADMISSION(
    "WorldServerJoin", "RemotePlayerSyncVetoPrecedesPublicationAndReplacement",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] {
            for (auto id : world.client_ids())
                EXPECT_TRUE(world.remove_client(id));
            EXPECT_TRUE(world.close());
        });
        auto script = std::make_shared<WorldServer::ScriptComponent>(root);
        WorldServerTestAccess::install_join_script(world, script);
        ASSERT_TRUE(script->init(world));
        ASSERT_TRUE(script->eval(R"LUA(
            function allowPlayerSync(clientId, id, store, state)
              world.setProperty("sample", {clientId, id, store, state, world.entityExists(id)})
              return store + state <= world.getProperty("limit", 0)
            end
            function samplePlayer(id)
              return world.playerSyncSize(id)
            end
        )LUA"));
        constexpr ConnectionId REMOTE = MIN_CLIENT_CONNECTION_ID;
        auto player = root.content().get<PlayerFactory>().value()->create().value();
        ASSERT_TRUE(player->finalize_creation());
        ASSERT_TRUE(player->move_to(Vec2F{1024, 1024}));
        auto id = connection_entity_space(REMOTE).value().first;
        auto spawn = SpawnTargetPosition(Vec2F{1024, 1024});
        for (auto version : {0u, 16u, 21u}) {
            SCOPED_TRACE(version);
            NetCompatibilityRules rules(version);
            auto packet = std::make_shared<EntityCreatePacket>(EntityType::Player,
                                                               player->net_store(rules).value(),
                                                               player->write_net_state(0, rules)
                                                                   .value()
                                                                   .first,
                                                               id);
            auto store = packet->storeData.size();
            auto state = packet->firstNetState.size();
            ASSERT_EQ(world.add_client(REMOTE, spawn, false, false, rules), true);
            ASSERT_TRUE(world.set_property("limit", store + state - 1));
            ASSERT_TRUE(
                world.handle_incoming_packets(REMOTE,
                                              {std::make_shared<WorldStartAcknowledgePacket>(),
                                               packet}));
            EXPECT_FALSE(world.entity(id));
            EXPECT_EQ(world.get_property("sample"),
                      Json(JsonArray{REMOTE, id, store, state, false}));
            ASSERT_TRUE(world.set_property("limit", store + state));
            ASSERT_TRUE(world.handle_incoming_packets(REMOTE, {packet}));
            auto admitted = world.entity(id);
            ASSERT_TRUE(admitted);
            auto measured = script->invoke<Json>("samplePlayer", id);
            ASSERT_TRUE(measured && *measured);
            EXPECT_EQ((**measured).get<unsigned>("clientId"), REMOTE);
            EXPECT_EQ((**measured).get<std::size_t>("storeBytes"), store);
            EXPECT_GT((**measured).get<std::size_t>("stateBytes").value(), 0u);
            ASSERT_TRUE(world.set_property("limit", 0));
            ASSERT_TRUE(world.handle_incoming_packets(REMOTE, {packet}));
            EXPECT_EQ(world.entity(id), admitted);
            EXPECT_EQ(world.get_property("sample"),
                      Json(JsonArray{REMOTE, id, store, state, true}));
            ASSERT_TRUE(world.remove_client(REMOTE));
            ASSERT_TRUE(script->invoke<Json>("samplePlayer", id).value().value().is_null());

            // Enter another world route with the same ID. Local play is not gated.
            ASSERT_EQ(world.add_client(REMOTE, spawn, true, false, rules), true);
            ASSERT_TRUE(
                world.handle_incoming_packets(REMOTE,
                                              {std::make_shared<WorldStartAcknowledgePacket>(),
                                               packet}));
            EXPECT_TRUE(world.entity(id));
            EXPECT_TRUE(script->invoke<Json>("samplePlayer", id).value().value().is_null());
            ASSERT_TRUE(world.remove_client(REMOTE));
        }
    });

const GameTestRegistration WORLD_MOD_DATA(
    "WorldServerJoin", "LuaModDataStaysOutOfEntryAndLivePropertyUpdates", [](GameTest& fixture) {
        auto created = create_scheduling_world(fixture.root());
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        auto script = std::make_shared<WorldServer::ScriptComponent>(fixture.root());
        WorldServerTestAccess::install_join_script(world, script);
        ASSERT_TRUE(script->init(world));
        auto result = script->eval(R"LUA(
            assert(world.getModData("map:1", 27) == 27)
            assert(world.setModData("map:1", {cell = "private"}))
            assert(world.getModData("map:1").cell == "private")
            assert(world.getProperty("map:1") == nil)
            world.setProperty("public", true)
        )LUA");
        ASSERT_TRUE(result) << result.error().what();
        constexpr auto ID = MIN_CLIENT_CONNECTION_ID;
        ASSERT_EQ(world.add_client(ID, SpawnTargetPosition(Vec2F{1024, 1024}), false), true);
        auto packets = world.get_outgoing_packets(ID);
        ASSERT_TRUE(packets && !packets->empty());
        auto start = as<WorldStartPacket>(packets->front());
        ASSERT_TRUE(start);
        auto properties = start->worldProperties.as<JsonObject>();
        ASSERT_TRUE(properties && properties->contains("public"));
        EXPECT_FALSE(properties->contains("map:1"));
        ASSERT_TRUE(script->eval(R"LUA(
            assert(world.setModData("map:1", nil))
            assert(world.getModData("map:1") == nil)
        )LUA"));
        auto updates = world.get_outgoing_packets(ID);
        ASSERT_TRUE(updates);
        EXPECT_TRUE(updates->empty());
        ASSERT_TRUE(world.remove_client(ID));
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
        EXPECT_EQ(detached.roster->subWorlds.value(B), B_WORLD);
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

const GameTestRegistration WORKER_PEER_DRAIN_CONCURRENCY(
    "WorldServerThread", "DepartureHandlerDoesNotBlockOtherIngress", [](GameTest& fixture) {
        using namespace std::chrono_literals;
        auto world = create_scheduling_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto worker = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
        ASSERT_TRUE(worker) << worker.error().what();
        auto& thread = **worker;
        auto probe = std::make_shared<PacketQueueProbe>(fixture.root());
        auto close = make_scope_exit([&] {
            if (probe->in_world())
                EXPECT_TRUE((*world)->remove_entity(probe->entity_id(), false));
            EXPECT_TRUE(thread.close());
        });
        constexpr ConnectionId LEAVING = MIN_CLIENT_CONNECTION_ID;
        constexpr ConnectionId OTHER = LEAVING + 1;
        auto spawn = SpawnTargetPosition(probe->position());
        ASSERT_EQ(thread.add_client(LEAVING, spawn, true), true);
        ASSERT_EQ(thread.add_client(OTHER, spawn, true), true);
        ASSERT_TRUE((*world)->add_entity(probe));
        auto ack = std::make_shared<WorldStartAcknowledgePacket>();
        auto request = std::make_shared<EntityMessagePacket>(probe->entity_id(), "gate",
                                                             JsonArray{}, Uuid(fixture.root().random()));
        thread.push_incoming_packets(LEAVING, {ack, request});
        auto departure = std::async(std::launch::async, [&] { return thread.remove_client(LEAVING); });
        auto release = make_scope_exit([&] { probe->resume.release(); });
        ASSERT_TRUE(probe->entered.try_acquire_for(5s));
        thread.push_incoming_packets(OTHER, {ack, std::make_shared<PingPacket>(19)});
        probe->resume.release();
        release.release();
        auto final = departure.get();
        ASSERT_TRUE(final) << final.error().what();
        auto other = thread.remove_client(OTHER);
        ASSERT_TRUE(other) << other.error().what();
        EXPECT_TRUE(std::ranges::any_of(*other, [](auto const& packet) {
            auto pong = as<PongPacket>(packet);
            return pong && pong->time == 19;
        }));
    });

const GameTestRegistration WORKER_PEER_FINAL_DRAIN(
    "WorldServerThread", "MalformedDeparturePreservesPrefixAndRequiresSuccessfulCleanup",
    [](GameTest& fixture) {
        for (bool failCleanup : {false, true}) {
            SCOPED_TRACE(failCleanup);
            auto world = create_scheduling_world(fixture.root());
            ASSERT_TRUE(world) << world.error().what();
            auto worker = WorldServerThread::create(*world, ClientShipWorldId(Uuid::nil()));
            ASSERT_TRUE(worker) << worker.error().what();
            auto& thread = **worker;
            auto close = make_scope_exit([&] { EXPECT_TRUE(thread.close()); });
            constexpr ConnectionId BAD = MIN_CLIENT_CONNECTION_ID;
            constexpr ConnectionId GOOD = BAD + 1;
            auto spawn = SpawnTargetPosition(Vec2F{1024, 1024});
            ASSERT_EQ(thread.add_client(BAD, spawn, true), true);
            ASSERT_EQ(thread.add_client(GOOD, spawn, true), true);
            auto script = std::make_shared<WorldServer::ScriptComponent>(fixture.root());
            if (failCleanup) {
                WorldServerTestAccess::install_join_script(**world, script);
                LuaCallbacks probe;
                ASSERT_TRUE(probe.register_callback("fail", []() -> std::expected<void, StarException> {
                    return std::unexpected(LuaHostError("departure hook failure"));
                }));
                ASSERT_TRUE(script->add_callbacks("probe", std::move(probe)));
                ASSERT_TRUE(script->init(**world));
                ASSERT_TRUE(script->eval(R"LUA(
                    function removeClient()
                        removeClient = nil
                        probe.fail()
                    end
                )LUA"));
            }
            auto otherId = connection_entity_space(GOOD).value().first;
            auto ack = std::make_shared<WorldStartAcknowledgePacket>();
            thread.push_incoming_packets(BAD, {ack, std::make_shared<PingPacket>(41),
                                               std::make_shared<EntityCreatePacket>(
                                                   EntityType::Player, ByteArray{}, ByteArray{}, otherId),
                                               std::make_shared<PingPacket>(42)});
            thread.push_incoming_packets(GOOD, {ack, std::make_shared<PingPacket>(51)});
            if (failCleanup) {
                testing::TestPartResultArray errors;
                auto rejected = [&] {
                    testing::ScopedFakeTestPartResultReporter capture(
                        testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                        &errors);
                    return thread.remove_client(BAD);
                }();
                ASSERT_FALSE(rejected);
                EXPECT_TRUE(rejected.error().is<LuaHostError>()) << rejected.error().what();
                EXPECT_TRUE(thread.server_error_occurred());
                ASSERT_TRUE(thread.has_client(BAD));
                ASSERT_GT(errors.size(), 0);
                for (int i = 0; i < errors.size(); ++i)
                    EXPECT_TRUE(std::string_view(errors.GetTestPartResult(i).message())
                                    .contains("departure hook failure"));
                thread.push_incoming_packet(BAD, std::make_shared<PingPacket>(43));
            }
            auto final = thread.remove_client(BAD);
            ASSERT_TRUE(final) << final.error().what();
            ASSERT_EQ(final->size(), 4u);
            auto pong = as<PongPacket>((*final)[2]);
            ASSERT_TRUE(pong);
            EXPECT_EQ(pong->time, 41);
            EXPECT_TRUE(as<WorldStopPacket>(final->back()));
            EXPECT_EQ(thread.server_error_occurred(), failCleanup);
            EXPECT_FALSE(thread.has_client(BAD));
            EXPECT_TRUE(thread.pull_outgoing_packets(BAD).empty());
            EXPECT_EQ(thread.snapshot().roster->registered, List<ConnectionId>{GOOD});
            auto healthy = thread.remove_client(GOOD);
            ASSERT_TRUE(healthy) << healthy.error().what();
            ASSERT_EQ(healthy->size(), 4u);
            auto healthyPong = as<PongPacket>((*healthy)[2]);
            ASSERT_TRUE(healthyPong);
            EXPECT_EQ(healthyPong->time, 51);
        }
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

const GameTestRegistration REPLICA_PACKET_FAILURES(
    "WorldServerJoin", "BadReplicaIsRetiredWithoutPublishingItsPartialState", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] {
            for (auto id : world.client_ids())
                EXPECT_TRUE(world.remove_client(id));
            EXPECT_TRUE(world.close());
        });
        constexpr ConnectionId OWNER = MIN_CLIENT_CONNECTION_ID, OBSERVER = OWNER + 1;
        Vec2F const center{1024, 1024};
        auto first = connection_entity_space(OWNER).value().first;
        auto second = first + 1;
        auto database = root.content().get<ProjectileDatabase>().value();
        for (auto protocol : {0u, 16u, 21u}) {
            SCOPED_TRACE(protocol);
            NetCompatibilityRules rules(protocol);
            for (auto client : {OWNER, OBSERVER}) {
                ASSERT_EQ(world.add_client(client, SpawnTargetPosition(center), false, false, rules),
                          true);
                ASSERT_TRUE(world.handle_incoming_packets(
                    client, {std::make_shared<WorldStartAcknowledgePacket>()}));
            }
            auto shot = database->create_projectile("grenade", JsonObject{{"scripts", JsonArray{}}});
            ASSERT_TRUE(shot);
            (*shot)->set_initial_position(center);
            (*shot)->set_initial_velocity({});
            auto store = (*shot)->net_store(rules).value();
            auto state = (*shot)->write_net_state(0, rules).value().first;
            auto publish = [&](EntityId id) {
                return std::make_shared<EntityCreatePacket>(EntityType::Projectile, store, state, id);
            };
            auto bad = publish(first);
            bad->firstNetState = {};
            ASSERT_TRUE(world.handle_incoming_packets(OWNER, {bad, publish(second)}));
            EXPECT_FALSE(world.entity(first));
            auto sibling = world.entity(second);
            ASSERT_TRUE(sibling);
            ASSERT_TRUE(world.handle_incoming_packets(OWNER, {publish(first)}));
            auto original = world.entity(first);
            ASSERT_TRUE(original);
            WorldServer::PacketFailure failure;
            EXPECT_FALSE(world.handle_incoming_packets(OWNER, {bad}, failure));
            EXPECT_EQ(failure, WorldServer::PacketFailure::Peer);
            EXPECT_EQ(world.entity(first), original);
            ASSERT_TRUE(WorldServerTestAccess::snapshot_region(world, OBSERVER, center));
            ASSERT_TRUE(world.get_outgoing_packets(OBSERVER));

            auto broken = std::make_shared<EntityUpdateSetPacket>(OWNER);
            broken->deltas[first] = ByteArray(1, '\1');
            auto ping = std::make_shared<PingPacket>(123);
            auto result = world.handle_incoming_packets(OWNER, {broken, ping});
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_FALSE(world.entity(first));
            EXPECT_FALSE(original->in_world());
            EXPECT_EQ(world.entity(second), sibling);
            auto replies = world.get_outgoing_packets(OWNER);
            ASSERT_TRUE(replies && !replies->empty());
            EXPECT_TRUE(as<PongPacket>(replies->back()));
            auto packets = world.get_outgoing_packets(OBSERVER);
            ASSERT_TRUE(packets);
            ASSERT_EQ(packets->size(), 1u);
            auto retirement = as<EntityDestroyPacket>(packets->front());
            ASSERT_TRUE(retirement);
            EXPECT_EQ(retirement->entityId, first);
            EXPECT_FALSE(retirement->death);
            EXPECT_TRUE(retirement->finalNetState.empty());
            ASSERT_TRUE(world.handle_incoming_packets(OWNER, {broken, publish(first)}));
            ASSERT_TRUE(world.entity(first));
            EXPECT_NE(world.entity(first), original);
            auto death = std::make_shared<EntityDestroyPacket>(first, ByteArray(1, '\1'), true);
            ASSERT_TRUE(world.handle_incoming_packets(OWNER, {death}));
            EXPECT_FALSE(world.entity(first));
            EXPECT_EQ(world.entity(second), sibling);
            // This payload is valid at birth. Its malformed periodic list is
            // first evaluated by the slave on the server's next world tick.
            auto late = database->create_projectile("grenade", JsonObject{
                {"scripts", JsonArray{}},
                {"periodicActions", JsonArray{JsonObject{{"time", 0}, {"repeat", true},
                                                         {"action", "actions"}, {"list", false}}}}});
            ASSERT_TRUE(late);
            (*late)->set_initial_position(center);
            (*late)->set_initial_velocity({});
            auto invalidAction = std::make_shared<EntityCreatePacket>(
                EntityType::Projectile, (*late)->net_store(rules).value(),
                (*late)->write_net_state(0, rules).value().first, first);
            ASSERT_TRUE(world.handle_incoming_packets(OWNER, {invalidAction}));
            ASSERT_TRUE(world.entity(first));
            auto updated = world.update(1.f / 60);
            ASSERT_TRUE(updated) << updated.error().what();
            EXPECT_FALSE(world.entity(first));
            EXPECT_EQ(world.entity(second), sibling);
            ASSERT_TRUE(world.remove_client(OWNER));
            ASSERT_TRUE(world.remove_client(OBSERVER));
        }
    });

const GameTestRegistration PLAYER_REPLICA_LIMITS(
    "WorldSnapshot", "OversizedPlayerDeltaRebasesOnlyRemoteObservers", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto created = create_scheduling_world(root);
        ASSERT_TRUE(created);
        auto& world = **created;
        auto close = make_scope_exit([&] {
            for (auto id : world.client_ids())
                EXPECT_TRUE(world.remove_client(id));
            EXPECT_TRUE(world.close());
        });
        constexpr ConnectionId OWNER = MIN_CLIENT_CONNECTION_ID, LOCAL = OWNER + 1,
                               REMOTE = OWNER + 2, OTHER = OWNER + 3;
        Vec2F const center{1024, 1024};
        for (auto client : {OWNER, LOCAL, REMOTE, OTHER}) {
            ASSERT_EQ(world.add_client(client, SpawnTargetPosition(center), client == LOCAL), true);
            ASSERT_TRUE(world.handle_incoming_packets(
                client, {std::make_shared<WorldStartAcknowledgePacket>()}));
        }
        auto id = connection_entity_space(OWNER).value().first;
        auto player = root.content().get<PlayerFactory>().value()->create().value();
        ASSERT_TRUE(player->finalize_creation());
        ASSERT_TRUE(player->move_to(center));
        auto create = std::make_shared<EntityCreatePacket>(
            EntityType::Player, player->net_store({}).value(),
            player->write_net_state(0, {}).value().first, id);
        WorldServer::PacketFailure failure;
        auto broken = std::make_shared<EntityCreatePacket>(EntityType::Player, ByteArray{},
                                                            ByteArray{}, id);
        ASSERT_FALSE(world.handle_incoming_packets(OWNER, {broken}, failure));
        EXPECT_EQ(failure, WorldServer::PacketFailure::Peer);
        EXPECT_FALSE(world.entity(id));
        {
            broken->storeData = ByteArray(PreparedPacketBatch::PACKET_SIZE_LIMIT, 'a');
            auto rejected = world.handle_incoming_packets(OWNER, {broken}, failure);
            ASSERT_FALSE(rejected);
            EXPECT_EQ(failure, WorldServer::PacketFailure::Peer);
            EXPECT_TRUE(rejected.error().is<WorldServerException>());
            EXPECT_FALSE(world.entity(id));
            broken.reset();
        }
        ASSERT_TRUE(world.handle_incoming_packets(OWNER, {create}));
        auto replica = as<Player>(world.entity(id));
        ASSERT_TRUE(replica);
        auto send = [&] {
            return WorldServerTestAccess::snapshot_region(world, {LOCAL, REMOTE, OTHER}, center);
        };
        ASSERT_TRUE(send());
        for (auto client : {LOCAL, REMOTE, OTHER})
            ASSERT_TRUE(world.get_outgoing_packets(client));

        replica->status_controller().set_status_property("wide", std::string(9u << 20, 'x'));
        auto heartbeat = std::make_shared<EntityUpdateSetPacket>(OWNER);
        ASSERT_TRUE(world.handle_incoming_packets(OWNER, {heartbeat}));
        ASSERT_TRUE(send());
        for (auto client : {LOCAL, REMOTE, OTHER}) {
            auto packets = world.get_outgoing_packets(client);
            ASSERT_TRUE(packets);
            unsigned drops = 0, updates = 0;
            for (auto const& packet : *packets) {
                if (auto update = as<EntityUpdateSetPacket>(packet);
                    update && update->deltas.contains(id))
                    ++updates;
                if (auto drop = as<EntityDestroyPacket>(packet); drop && drop->entityId == id) {
                    EXPECT_FALSE(drop->death);
                    EXPECT_TRUE(drop->finalNetState.empty());
                    ++drops;
                }
            }
            EXPECT_EQ(updates, client == LOCAL ? 1u : 0u);
            EXPECT_EQ(drops, client == LOCAL ? 0u : 1u);
        }
        ASSERT_TRUE(send());
        for (auto client : {LOCAL, REMOTE, OTHER}) {
            unsigned creates = 0;
            auto packets = world.get_outgoing_packets(client);
            ASSERT_TRUE(packets);
            for (auto const& packet : *packets) {
                if (auto birth = as<EntityCreatePacket>(packet); birth && birth->entityId == id) {
                    ++creates;
                    EXPECT_GT(birth->firstNetState.size(), 8u << 20);
                }
            }
            EXPECT_EQ(creates, client == LOCAL ? 0u : 1u);
        }
        heartbeat->deltas[id] = ByteArray(1, '\1');
        ASSERT_FALSE(world.handle_incoming_packets(OWNER, {heartbeat}, failure));
        EXPECT_EQ(failure, WorldServer::PacketFailure::Peer);
        EXPECT_FALSE(world.entity(id));
        EXPECT_TRUE(world.has_client(REMOTE));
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
        auto skipped = send();
        EntityIdentityFixture::assign(*replica, std::move(identity));
        ASSERT_TRUE(skipped) << skipped.error().what();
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
