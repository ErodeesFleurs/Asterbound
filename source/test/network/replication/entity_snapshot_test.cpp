#include "gtest/gtest.h"

import std;
import star.actor_movement_controller;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.encode;
import star.entity;
import star.entity_factory;
import star.entity_map;
import star.entity_registry;
import star.motion_storage;
import star.execution;
import star.liquid_types;
import star.simulation_batches;
import star.movement_controller_lua_bindings;
import star.net_element;
import star.data_stream_devices;
import star.damage;
import star.damage_manager;
import star.damage_types;
import star.poly;
import star.rect;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.item_drop;
import star.json;
import star.json_extra;
import star.list;
import star.lua;
import star.lua_root;
import star.message_types;
import star.mobile_entity;
import star.movement_controller;
import star.net_compatibility;
import star.net_packets;
import star.plant;
import star.plant_drop;
import star.player;
import star.player_factory;
import star.player_inventory;
import star.projectile;
import star.projectile_database;
import star.root;
import star.rpc_promise;
import star.set;
import star.status_controller;
import star.string;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.world_lua_bindings;
import star.world_server;
import star.world_geometry;
import star.warping;

using namespace Star;

namespace {
struct SnapshotWorld {
    ~SnapshotWorld() {
        context.reset();
        lua.reset();
        if (world)
            EXPECT_TRUE(world->close());
    }

    std::expected<void, StarException> init(Root& root) {
        auto file = File::ephemeral_file(root.random());
        if (!file)
            return std::unexpected(std::move(file.error()));
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*file));
        if (!created)
            return std::unexpected(std::move(created.error()));
        world = std::move(*created);
        world->set_spawning_enabled(false);
        auto madeLua = LuaRoot::create(root);
        if (!madeLua)
            return std::unexpected(std::move(madeLua.error()));
        lua = std::move(*madeLua);
        auto madeContext = lua->create_context(StringList{});
        if (!madeContext)
            return std::unexpected(std::move(madeContext.error()));
        context = std::move(*madeContext);
        auto callbacks = lua_bindings::make_world_callbacks(root.spatial_logger(), *world);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        return context->set_callbacks("world", *callbacks);
    }

    std::shared_ptr<WorldServer> world;
    std::shared_ptr<LuaRoot> lua;
    std::optional<LuaContext> context;
};

std::expected<Json, StarException> snapshot(SnapshotWorld& setup, EntityId id) {
    return setup.context->invoke_path<Json>("world.entitySnapshot", id);
}

const GameTestRegistration WORLD_CALLBACK_DOMAINS(
    "LuaEntityBindings", "WorkerGeometryDoesNotExposeWorldWritesOrOverrideHostCallbacks",
    [](GameTest& fixture) {
        SnapshotWorld setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto worker = lua_bindings::make_world_thread_callbacks(fixture.root().spatial_logger(),
                                                                *setup.world);
        ASSERT_TRUE(worker && setup.context->set_callbacks("worker", *worker));
        auto domains = setup.context->eval<void>(R"LUA(
            assert(worker.magnitude({3, 4}) == 5 and worker.size()[1] == world.size()[1])
            assert(worker.spawnProjectile == nil and worker.setProperty == nil)
            assert(world.isServer() and not world.isClient() and world.mainPlayer == nil)
        )LUA");
        ASSERT_TRUE(domains) << domains.error().what();

        ASSERT_TRUE(worker->register_callback("setProperty", [] { return false; }));
        ASSERT_TRUE(worker->register_callback("getProperty", [] { return false; }));
        auto combined = lua_bindings::make_world_callbacks(*setup.world, std::move(*worker));
        ASSERT_FALSE(combined);
        EXPECT_TRUE(std::string_view(combined.error().what()).contains("'getProperty'"));
    });

const GameTestRegistration ENTITY_MESSAGE_BATCH(
    "EntityMessage", "MalformedArgumentsDoNotAbortServerPacketBatch", [](GameTest& fixture) {
        class MessageTarget final : public Entity {
        public:
            explicit MessageTarget(Root& root) : Entity(root) {}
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
                                                  JsonArray const& args) override {
                ++calls;
                if (message == "mixed")
                    return std::unexpected(
                        JsonException("invalid payload")
                            .with_related(StarException("rollback failed"), "rollback"));
                auto payload = args.get(0).get("value");
                if (!payload)
                    return std::unexpected(std::move(payload.error()));
                return ChainableJsonMessageResponse(std::move(*payload));
            }
            unsigned calls = 0;
        };
        SnapshotWorld setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto& world = *setup.world;
        auto target = std::make_shared<MessageTarget>(fixture.root());
        ASSERT_TRUE(world.add_entity(target));
        auto id = target->entity_id();
        auto remove = make_scope_exit([&] { EXPECT_TRUE(world.remove_entity(id, false)); });
        constexpr auto CLIENT = MIN_CLIENT_CONNECTION_ID;
        auto added = world.add_client(CLIENT, SpawnTargetPosition(target->position()), true);
        ASSERT_TRUE(added && *added);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT,
                                          {std::make_shared<WorldStartAcknowledgePacket>()}));
        ASSERT_TRUE(world.get_outgoing_packets(CLIENT));
        Uuid bad = Uuid::nil();
        Uuid good(fixture.root().random());
        auto malformed = std::make_shared<EntityMessagePacket>(id, "probe", JsonArray{}, bad);
        auto valid =
            std::make_shared<EntityMessagePacket>(id, "probe", JsonArray{JsonObject{{"value", 19}}},
                                                  good);
        ASSERT_TRUE(world.handle_incoming_packets(CLIENT, {malformed, valid}));
        auto replies = world.get_outgoing_packets(CLIENT);
        ASSERT_TRUE(replies);
        ASSERT_EQ(replies->size(), 2u);
        auto rejected = as<EntityMessageResponsePacket>(replies->front());
        auto accepted = as<EntityMessageResponsePacket>(replies->back());
        ASSERT_TRUE(rejected && !rejected->response);
        EXPECT_EQ(rejected->uuid, bad);
        EXPECT_EQ(rejected->response.error(), "Entity message handling failed");
        ASSERT_TRUE(accepted && accepted->response);
        EXPECT_EQ(accepted->uuid, good);
        EXPECT_EQ(*accepted->response, Json(19));
        EXPECT_EQ(target->calls, 2u);
        EXPECT_TRUE(world.has_client(CLIENT));

        auto local = world.send_entity_message(id, "probe", {});
        ASSERT_TRUE(local);
        EXPECT_EQ(local->failed(), true);
        auto mixed = world.send_entity_message(id, "mixed", {});
        ASSERT_FALSE(mixed);
        EXPECT_TRUE(mixed.error().has_related_error());
    });

const GameTestRegistration
    MISSING_SNAPSHOT("EntitySnapshot", "MissingEntityReturnsNil", [](GameTest& fixture) {
        SnapshotWorld setup;
        auto initialized = setup.init(fixture.root());
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto result = setup.context->eval<bool>("return world.entitySnapshot(2147483647) == nil");
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_TRUE(*result);
    });

const GameTestRegistration
    DROP_PHYSICS("ItemDrop", "TickRestoresDropPhysicsAfterControllerEdits", [](GameTest& fixture) {
        SnapshotWorld setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "create server world"))
            return;
        auto descriptor = ItemDescriptor::create("dirtmaterial", 7);
        if (!fixture.check(bool(descriptor), "create material descriptor"))
            return;
        auto thrown =
            ItemDrop::throw_drop(fixture.root(), *descriptor, Vec2F(1024, 1024), {}, {}, true);
        if (!fixture.check(thrown && *thrown && bool(setup.world->add_entity(*thrown)),
                           "throw material into world"))
            return;
        auto& drop = **thrown;
        auto stored = drop.disk_store();
        if (!fixture.check(stored && stored->get<bool>("eternal") == true &&
                               stored->get<String>("mode") == "Intangible",
                           "thrown descriptor retains lifetime and pickup delay"))
            return;
        if (!fixture.check(bool(drop.update(1.0f / 60, 1)),
                           "advance drop before modifying controller"))
            return;
        auto& controller = drop.movement_controller();
        MovementParameters changed;
        changed.gravityEnabled = false;
        changed.collisionEnabled = false;
        changed.maxMovementPerStep = 2.0f;
        if (!fixture.check(bool(controller.apply_parameters(changed)), "change live drop physics"))
            return;
        constexpr float DT = 1.0f / 60;
        drop.set_intangible_time(2 * DT);
        if (!fixture.check(bool(setup.world->update(DT)), "advance drop after controller change"))
            return;
        auto const& current = controller.parameters();
        fixture.check(current.gravityEnabled == true && current.collisionEnabled == true &&
                          current.maxMovementPerStep == 2.0f,
                      "drop restores gravity and collision without resetting unrelated movement "
                      "settings");
        EXPECT_FALSE(drop.pickup_available());
        ASSERT_TRUE(setup.world->update(DT));
        ASSERT_TRUE(drop.pickup_available());
        auto id = drop.entity_id();
        auto taken = drop.take();
        ASSERT_TRUE(taken && *taken);
        EXPECT_EQ((*taken)->count(), 7u);
        ASSERT_TRUE(setup.world->update(DT));
        EXPECT_FALSE(setup.world->entity(id));
    });

const GameTestRegistration PERSISTENT_SNAPSHOT(
    "EntitySnapshot", "VersionedPersistentEntityRoundTrips", [](GameTest& fixture) {
        SnapshotWorld setup;
        auto initialized = setup.init(fixture.root());
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto descriptor =
            ItemDescriptor::create("dirtmaterial", 7,
                                   JsonObject{{"snapshotMarker", "native disk payload"}});
        ASSERT_TRUE(descriptor) << descriptor.error().what();
        auto drop =
            ItemDrop::create_randomized_drop(fixture.root(), *descriptor, Vec2F(1024, 1024));
        ASSERT_TRUE(drop) << drop.error().what();
        ASSERT_TRUE(setup.world->add_entity(*drop));
        auto luaBounds = setup.context->eval<Json>(
            Star::format("world.entity({}):metaBoundBox()", (*drop)->entity_id()));
        if (!fixture.check(luaBounds && *luaBounds == json_from_rectf((*drop)->meta_bound_box()),
                           "legacy Lua metaBoundBox returns the drop's native bounds"))
            return;
        auto original = (*drop)->disk_store();
        ASSERT_TRUE(original) << original.error().what();
        auto result = snapshot(setup, (*drop)->entity_id());
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(result->get<String>("schema"), String("asterbound.entitySnapshot"));
        EXPECT_EQ(result->get<std::int64_t>("schemaVersion"), 1);
        EXPECT_EQ(result->get<String>("type"), String("itemDrop"));
        EXPECT_EQ(result->get<std::int64_t>("entityId"), (*drop)->entity_id());
        EXPECT_EQ(result->get("position"), json_from_vec2f((*drop)->position()));
        EXPECT_EQ(result->get<String>("authority"), String("master"));
        EXPECT_EQ(result->get<bool>("complete"), true);
        EXPECT_EQ(result->get<String>("format"), String("disk"));
        auto data = result->get("data");
        ASSERT_TRUE(data);
        auto versioned = VersionedJson::from_json(*data);
        ASSERT_TRUE(versioned) << versioned.error().what();
        EXPECT_EQ(versioned->identifier, String("ItemDropEntity"));
        EXPECT_EQ(versioned->content, *original);
        auto factory = fixture.root().content().get<EntityFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto restored = (*factory)->load_versioned_entity(*versioned);
        ASSERT_TRUE(restored) << restored.error().what();
        auto restoredDrop = as<ItemDrop>(*restored);
        ASSERT_TRUE(restoredDrop);
        EXPECT_EQ(restoredDrop->item()->descriptor(), *descriptor);
        EXPECT_EQ(restoredDrop->position(), (*drop)->position());
        EXPECT_EQ((*drop)->disk_store(), *original);
        EXPECT_EQ(snapshot(setup, (*drop)->entity_id()), *result);
    });

const GameTestRegistration REPLICA_PLAYER_SNAPSHOT(
    "EntitySnapshot", "RemotePlayerDiskSnapshotIsExplicitlyNonAuthoritative",
    [](GameTest& fixture) {
        SnapshotWorld setup;
        auto initialized = setup.init(fixture.root());
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        ASSERT_TRUE((*player)->set_name("Snapshot remote player"));
        ASSERT_TRUE((*player)->finalize_creation());
        (*player)->set_generic_property("snapshotUnsentSecret", Json("not transmitted"));
        auto originalDisk = (*player)->disk_store();
        ASSERT_TRUE(originalDisk) << originalDisk.error().what();
        NetCompatibilityRules rules;
        auto store = (*player)->net_store(rules);
        ASSERT_TRUE(store) << store.error().what();
        auto state = (*player)->write_net_state(0, rules);
        ASSERT_TRUE(state) << state.error().what();
        auto joined =
            setup.world->add_client(MIN_CLIENT_CONNECTION_ID,
                                    SpawnTargetPosition(Vec2F(1024, 1024)), true, false, rules);
        ASSERT_TRUE(joined) << joined.error().what();
        ASSERT_TRUE(*joined);
        auto space = connection_entity_space(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(space) << space.error().what();
        EntityId id = space->first;
        auto packet =
            std::make_shared<EntityCreatePacket>(EntityType::Player, *store, state->first, id);
        ASSERT_TRUE(
            setup.world->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                 {std::make_shared<WorldStartAcknowledgePacket>(),
                                                  packet}));
        auto remote = as<Player>(setup.world->entity(id));
        ASSERT_TRUE(remote) << "real EntityCreate must publish a slave player";
        ASSERT_TRUE(remote->is_slave());
        EXPECT_EQ(remote->get_generic_property("snapshotUnsentSecret"), Json());
        // Locally present replica-only data must still use the full disk dispatcher.
        remote->set_generic_property("snapshotLocalReplicaMarker", Json("retained"));
        auto localDisk = remote->disk_store();
        ASSERT_TRUE(localDisk) << localDisk.error().what();
        auto result = snapshot(setup, id);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(result->get<String>("type"), String("player"));
        EXPECT_EQ(result->get<String>("authority"), String("replica"));
        EXPECT_EQ(result->get<bool>("complete"), false);
        EXPECT_EQ(result->get<String>("format"), String("disk"));
        auto data = result->get("data");
        ASSERT_TRUE(data);
        auto versioned = VersionedJson::from_json(*data);
        ASSERT_TRUE(versioned) << versioned.error().what();
        EXPECT_EQ(versioned->identifier, String("PlayerEntity"));
        EXPECT_EQ(versioned->content, *localDisk);
        EXPECT_NE(versioned->content, *originalDisk);
        auto inventory = versioned->content.get("inventory");
        ASSERT_TRUE(inventory);
        auto quests = versioned->content.get("quests");
        ASSERT_TRUE(quests);
        auto scripts = versioned->content.get("genericScriptStorage");
        ASSERT_TRUE(scripts);
        auto properties = versioned->content.get("genericProperties");
        ASSERT_TRUE(properties);
        EXPECT_EQ(properties->get<String>("snapshotLocalReplicaMarker"), String("retained"));
        auto warnings = result->get<JsonArray>("warnings");
        ASSERT_TRUE(warnings);
        ASSERT_FALSE(warnings->empty());
        bool unsynchronizedWarning = false;
        for (auto const& warning : *warnings) {
            auto text = warning.as<String>();
            ASSERT_TRUE(text);
            auto contains = text->contains("not synchronized");
            ASSERT_TRUE(contains) << contains.error().what();
            unsynchronizedWarning |= *contains;
        }
        EXPECT_TRUE(unsynchronizedWarning);
        EXPECT_EQ(remote->disk_store(), *localDisk);
    });

const GameTestRegistration PLAYER_SYNC_SIZE(
    "EntitySnapshot", "PlayerSyncSizeMatchesWireWithoutConsumingUpdates", [](GameTest& fixture) {
        SnapshotWorld setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        ASSERT_TRUE((*player)->finalize_creation());

        constexpr std::size_t ITEM_BYTES = 256 * 1024, NAME_BYTES = 32 * 1024;
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto descriptor =
            ItemDescriptor::create("dirtmaterial", 1,
                                   JsonObject{{"payload", std::string(ITEM_BYTES, 'i')}});
        ASSERT_TRUE(descriptor);
        auto item = (*database)->item(std::move(*descriptor));
        ASSERT_TRUE(item && *item);
        auto left = (*player)->inventory()->add_to_bags(std::move(*item));
        ASSERT_TRUE(left && !*left);

        NetCompatibilityRules admin(OPEN_PROTOCOL_VERSION, true);
        auto store = (*player)->net_store(admin);
        auto state = (*player)->write_net_state(0, admin);
        ASSERT_TRUE(store && state);
        auto joined =
            setup.world->add_client(MIN_CLIENT_CONNECTION_ID,
                                    SpawnTargetPosition(Vec2F(1024, 1024)), true, false, admin);
        ASSERT_TRUE(joined && *joined);
        auto space = connection_entity_space(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(space);
        auto packet = std::make_shared<EntityCreatePacket>(EntityType::Player, std::move(*store),
                                                           std::move(state->first), space->first);
        ASSERT_TRUE(
            setup.world->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                 {std::make_shared<WorldStartAcknowledgePacket>(),
                                                  packet}));
        auto remote = as<Player>(setup.world->entity(space->first));
        ASSERT_TRUE(remote && remote->is_slave());

        auto baseline = remote->write_net_state(0, admin);
        ASSERT_TRUE(baseline);
        ASSERT_TRUE((*player)->read_net_state(baseline->first, 0, admin));
        String name(std::string(NAME_BYTES, 'n'));
        ASSERT_TRUE(remote->set_name(name));
        remote->status_controller().set_status_property("testPayload", std::string(4096, 's'));
        auto measured = remote->sync_size(admin);
        ASSERT_TRUE(measured) << measured.error().what();
        EXPECT_EQ(remote->sync_size(admin), *measured);
        auto delta = remote->write_net_state(baseline->second, admin);
        ASSERT_TRUE(delta) << delta.error().what();
        EXPECT_EQ(delta->second, baseline->second + 1);
        ASSERT_FALSE(delta->first.empty());
        ASSERT_TRUE((*player)->read_net_state(delta->first, 0, admin));
        EXPECT_EQ((*player)->name(), name);
        EXPECT_EQ((*player)->status_controller().status_property("testPayload"),
                  Json(std::string(4096, 's')));

        auto version = delta->second;
        for (auto rules :
             {admin, NetCompatibilityRules{}, NetCompatibilityRules(LEGACY_VERSION, true)}) {
            auto sizes = remote->sync_size(rules);
            ASSERT_TRUE(sizes) << sizes.error().what();
            auto actualStore = remote->net_store(rules);
            auto actualState = remote->write_net_state(0, rules);
            ASSERT_TRUE(actualStore && actualState);
            EXPECT_EQ(actualState->second, ++version);
            EXPECT_EQ(sizes->get<std::uint64_t>("storeBytes"), actualStore->size());
            EXPECT_EQ(sizes->get<std::uint64_t>("stateBytes"), actualState->first.size());
            if (rules == admin)
                EXPECT_EQ(*sizes, *measured);

            DataStreamBuffer field;
            field.set_stream_compatibility_version(rules);
            ASSERT_TRUE(remote->inventory()->net_store(field, rules));
            EXPECT_EQ(sizes->get<std::uint64_t>("inventoryBytes"), field.size());
            EXPECT_EQ(field.size() >= ITEM_BYTES, rules.is_admin());
            field.clear();
            ASSERT_TRUE(remote->status_controller().net_store(field, rules));
            EXPECT_EQ(sizes->get<std::uint64_t>("statusBytes"), field.size());
            auto identity = sizes->get<std::uint64_t>("identityBytes");
            ASSERT_TRUE(identity);
            // Modern records include both the identity field and dynamic humanoid.
            EXPECT_EQ(*identity / NAME_BYTES, rules.is_legacy() ? 1u : 2u);

            std::uint64_t sum = 0;
            for (std::string_view key : {"inventoryBytes", "armorBytes", "toolsBytes",
                                         "statusBytes", "identityBytes", "otherBytes"}) {
                auto value = sizes->get<std::uint64_t>(key);
                ASSERT_TRUE(value && *value > 0) << key;
                sum += *value;
            }
            EXPECT_EQ(sum, actualState->first.size());
        }
    });

const GameTestRegistration MOTION_COLUMNS(
    "MotionStorage", "LuaWarpSwapAndInterpolatedWireShareTheSameRows", [](GameTest& fixture) {
        SnapshotWorld setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto database = fixture.root().content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        EntityMap map({2048, 2048}, 1, 64);
        auto& registry = map.registry();
        auto const& motion = registry.motion();
        std::vector<std::shared_ptr<Projectile>> owners;
        auto cleanup = make_scope_exit([&] {
            setup.context.reset();
            for (auto const& projectile : owners) {
                map.remove_entity(projectile->entity_id());
                EXPECT_TRUE(projectile->uninit());
            }
        });
        auto spawn = [&](EntityId id) -> std::expected<void, StarException> {
            auto projectile = (*database)->create_projectile("grenade");
            if (!projectile)
                return std::unexpected(std::move(projectile.error()));
            (*projectile)->set_initial_position({float(id), 1024});
            if (auto result = (*projectile)->init(*setup.world, id, EntityMode::Master); !result)
                return result;
            owners.push_back(*projectile);
            return map.add_entity(*projectile);
        };
        for (EntityId id = 1; id <= 33; ++id)
            ASSERT_TRUE(spawn(id));
        auto stale = map.handle(1);
        auto target = map.handle(33);
        auto& sender = owners.back()->movement_controller();
        auto& receiver = owners[1]->movement_controller();
        auto defaults = receiver.parameters().mass;
        ASSERT_TRUE(defaults);
        ASSERT_TRUE(map.remove_entity(stale));
        EXPECT_EQ(owners.front()->position(), Vec2F(1, 1024));
        ASSERT_TRUE(owners.front()->uninit());
        owners.erase(owners.begin());
        ASSERT_TRUE(spawn(1));
        EXPECT_FALSE(motion.index(stale));
        EXPECT_FALSE(registry.acknowledge_motion(stale, 1, MotionChange::All));
        ASSERT_EQ(motion.index(target), 0u);
        EXPECT_EQ(motion.handles().front(), target);
        auto initial = motion.revisions().front().version;
        ASSERT_TRUE(registry.acknowledge_motion(target, initial, MotionChange::All));
        auto callbacks = lua_bindings::make_movement_controller_callbacks(sender);
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(setup.context->set_callbacks("mcontroller", *callbacks));
        auto moved = setup.context->eval<bool>(R"LUA(
            mcontroller.setPosition({2047, 800})
            mcontroller.translate({4, 1})
            mcontroller.applyParameters({mass = 19, speedLimit = 5, gravityEnabled = false})
            mcontroller.setVelocity({6, 8})
            mcontroller.setRotation(0.5)
            return mcontroller.xPosition() == 3 and mcontroller.yPosition() == 801
        )LUA");
        ASSERT_TRUE(moved) << moved.error().what();
        EXPECT_TRUE(*moved);
        EXPECT_EQ(receiver.parameters().mass, defaults);
        EXPECT_EQ(motion.column<MotionScalar::Mass>().front(), 19);
        EXPECT_FALSE(motion.column<MotionFlag::GravityEnabled>().front());
        EXPECT_EQ(motion.column<MotionScalar::X>().front(), 3);
        EXPECT_EQ(motion.column<MotionScalar::Y>().front(), 801);
        EXPECT_FLOAT_EQ(motion.column<MotionScalar::Vx>().front(), 3);
        EXPECT_FLOAT_EQ(motion.column<MotionScalar::Vy>().front(), 4);
        EXPECT_EQ(motion.column<MotionScalar::Rotation>().front(), 0.5f);
        EXPECT_EQ(owners.back()->position(), Vec2F(1, 1024));
        EXPECT_FALSE(registry.acknowledge_motion(target, initial, MotionChange::All));
        auto changed = motion.revisions().front();
        EXPECT_TRUE(changed.changed(MotionChange::Position));
        EXPECT_TRUE(changed.changed(MotionChange::Velocity));
        EXPECT_TRUE(changed.changed(MotionChange::Physics));
        EXPECT_TRUE(changed.changed(MotionChange::Rotation));
        ASSERT_TRUE(registry.acknowledge_motion(target, changed.version, MotionChange::Velocity));
        EXPECT_FALSE(motion.revisions().front().changed(MotionChange::Velocity));
        EXPECT_TRUE(motion.revisions().front().changed(MotionChange::Position));
        sender.set_velocity(sender.velocity());
        EXPECT_EQ(motion.revisions().front().version, changed.version);

        sender.set_collision_poly(PolyF(RectF(-2, -1, 1, 4)));
        auto rotated = sender.collision_poly();
        rotated.rotate(0.5f);
        EXPECT_EQ(motion.column<MotionScalar::Left>().front(), rotated.bounding_box().x_min());
        EXPECT_EQ(sender.collision_bound_box(), sender.collision_body().bounding_box());
        NetElementVersion version;
        sender.init_net_version(std::cref(version));
        auto resetVersion = make_scope_exit([&] { sender.init_net_version(); });
        DataStreamBuffer full;
        ASSERT_TRUE(sender.net_store(full));
        ASSERT_TRUE(full.seek(0));
        ASSERT_TRUE(receiver.net_load(full, {}));
        EXPECT_EQ(receiver.position(), sender.position());
        EXPECT_EQ(receiver.collision_bound_box(), sender.collision_bound_box());
        ASSERT_TRUE(receiver.enable_net_interpolation());
        auto from = version.increment();
        sender.set_position({7, 803});
        sender.set_rotation(0);
        sender.set_collision_poly(PolyF(RectF(-5, -1, 3, 2)));
        DataStreamBuffer delta;
        auto written = sender.write_net_delta(delta, from);
        ASSERT_TRUE(written && *written);
        ASSERT_TRUE(delta.seek(0));
        ASSERT_TRUE(receiver.read_net_delta(delta, 1.0f));
        ASSERT_TRUE(receiver.tick_net_interpolation(0.5f));
        EXPECT_EQ(motion.column<MotionScalar::X>()[1], receiver.x_position());
        EXPECT_NE(receiver.x_position(), 7);
        ASSERT_TRUE(receiver.disable_net_interpolation());
        EXPECT_EQ(motion.column<MotionScalar::X>()[1], 7);
        EXPECT_EQ(motion.column<MotionScalar::Left>()[1], -5);
        EXPECT_EQ(receiver.collision_bound_box(), RectF(2, 802, 10, 805));
        sender.set_collision_poly({});
        EXPECT_EQ(sender.local_bound_box(), RectF::null());
        EXPECT_EQ(sender.collision_bound_box(), RectF::null());
        for (EntityId id = 34; id <= 1025; ++id)
            ASSERT_TRUE(spawn(id));
        MovementParameters freeMotion;
        freeMotion.gravityEnabled = false;
        freeMotion.collisionEnabled = false;
        freeMotion.frictionEnabled = false;
        freeMotion.maxMovementPerStep = 0.25f;
        auto scalar = MovementController::create(fixture.root(), sender.parameters());
        ASSERT_TRUE(scalar);
        (*scalar)->init(*setup.world);
        auto release = make_scope_exit([&] { (*scalar)->uninit(); });
        for (auto& controller : {std::ref(sender), std::ref(**scalar)}) {
            ASSERT_TRUE(controller.get().apply_parameters(freeMotion));
            controller.get().set_position({2047.75f, 800});
            controller.get().set_velocity({4, 2});
        }
        for (int pass = 0; pass < 3; ++pass) {
            ASSERT_TRUE(registry.motion().prepare(0.25f, fixture.root().simulation_batches(),
                                                  setup.world->geometry()));
            if (pass == 2) {
                sender.set_velocity({-2, 1});
                (*scalar)->set_velocity({-2, 1});
            }
            ASSERT_TRUE(sender.tick_master(0.25f));
            ASSERT_TRUE((*scalar)->tick_master(0.25f));
            EXPECT_EQ(sender.position(), (*scalar)->position());
            EXPECT_EQ(sender.velocity(), (*scalar)->velocity());
        }
        auto retired = map.remove_entity(target);
        ASSERT_TRUE(retired);
        EXPECT_EQ(sender.position(), (*scalar)->position());
        sender.set_position({100, 100});
        ASSERT_TRUE(map.entity(1));
        EXPECT_EQ(map.entity(1)->position(), Vec2F(1, 1024));
        EXPECT_EQ(owners.back()->position(), Vec2F(1025, 1024));
    });

const GameTestRegistration SORTED_SNAPSHOT(
    "EntityMap", "NestedTypeUpdateDoesNotPublishRetiredEntries", [](GameTest& fixture) {
        SnapshotWorld setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto database = fixture.root().content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        EntityMap map({2048, 2048}, 1, 64);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto insert = [&](EntityId id) -> std::expected<void, StarException> {
            auto shot = (*database)->create_projectile("grenade");
            if (!shot)
                return std::unexpected(std::move(shot.error()));
            (*shot)->set_initial_position({float(id), 1024});
            if (auto init = (*shot)->init(*setup.world, id, EntityMode::Master); !init)
                return init;
            return map.add_entity(*shot);
        };
        for (EntityId id = 1; id <= 40; ++id)
            ASSERT_TRUE(insert(id));
        std::vector<EntityHandle> expected, observed;
        auto record = [](auto& out) {
            return [&out](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                out.push_back(h);
                return {};
            };
        };
        auto fresh = [&] {
            expected.clear();
            return map.update_all_entities(record(expected), [](auto const& a, auto const& b) {
                return a->entity_type() < b->entity_type();
            });
        };
        ASSERT_TRUE(fresh());
        ASSERT_TRUE(map.update_by_type(record(observed)));
        ASSERT_EQ(observed, expected);
        auto retired = expected.back();
        observed.clear();
        std::vector<EntityHandle> nested;
        ASSERT_TRUE(map.update_by_type(
            [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                observed.push_back(h);
                if (observed.size() != 1)
                    return {};
                auto removed = map.remove_entity(retired);
                if (!removed)
                    return std::unexpected(StarException("Lost pending registration"));
                if (auto closed = removed->uninit(); !closed)
                    return closed;
                if (auto added = insert(retired.id); !added)
                    return added;
                return map.update_by_type(record(nested));
            }));
        expected.pop_back();
        EXPECT_EQ(observed, expected);
        observed.clear();
        ASSERT_TRUE(map.update_by_type(record(observed)));
        ASSERT_TRUE(fresh());
        EXPECT_EQ(nested, expected);
        EXPECT_EQ(observed, expected);
        EXPECT_NE(map.handle(retired.id), retired);
    });

const GameTestRegistration COASTING_FLIGHTS(
    "MotionStorage", "CoastingPartitionsMatchDetachedAcrossLimitsAndInvalidation",
    [](GameTest& fixture) {
        SnapshotWorld setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto database = fixture.root().content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        EntityMap map({2048, 2048}, 1, 32768);
        Json settings = JsonObject{{"scripts", JsonArray{}},
                                   {"periodicActions", JsonArray{}},
                                   {"timeToLive", 10},
                                   {"acceleration", 0},
                                   {"movementSettings", JsonObject{{"collisionEnabled", false},
                                                                   {"gravityEnabled", false},
                                                                   {"frictionEnabled", false},
                                                                   {"maxMovementPerStep", 0.25f}}}};
        struct Lane {
            Vec2F position;
            Vec2F velocity;
        };
        // The first packet crosses both seams and clamps both vertical limits.
        // The second straddles exact step boundaries and includes a stationary row.
        std::array lanes{Lane{{2047.875f, 800}, {4, 2}}, Lane{{0.125f, 900}, {-4, 2}},
                         Lane{{51, 2047.875f}, {2, 4}}, Lane{{60, 0.125f}, {2, -4}},
                         Lane{{11, 821}, {std::nextafter(2.f, 0.f), 0}}, Lane{{51, 821}, {2, 0}},
                         Lane{{31, 810}, {std::nextafter(2.f, 3.f), 0}}, Lane{{12, 811}, {}},
                         Lane{{11.125f, 400}, {1.5f, -0.75f}}, Lane{{52.375f, 610}, {-1.5f, 0.25f}},
                         Lane{{30, 910}, {-0.25f, -1.125f}}, Lane{{1020, 850}, {0.625f, 1.375f}},
                         // Only the second lane needs the wrap correction.
                         Lane{{21, 811}, {1, 0}}, Lane{{2047.9375f, 811}, {1, 0}},
                         Lane{{23, 811}, {1, 0}}, Lane{{24, 811}, {1, 0}}};
        std::vector<std::shared_ptr<Projectile>> shots;
        auto release = make_scope_exit([&] {
            for (auto const& shot : shots) {
                if (map.entity(shot->entity_id()) == shot)
                    map.remove_entity(shot->entity_id());
                EXPECT_TRUE(shot->uninit());
            }
        });
        // Two coasting partitions and an uneven scalar tail. Detached
        // references use the same world but cannot consume a staged plan.
        constexpr std::size_t COUNT = 16387;
        for (std::size_t i = 0; i < COUNT + lanes.size(); ++i) {
            auto const& lane = lanes[i % lanes.size()];
            auto shot = (*database)->create_projectile("grenade", settings);
            ASSERT_TRUE(shot);
            (*shot)->set_initial_position(lane.position);
            (*shot)->set_initial_velocity(lane.velocity);
            ASSERT_TRUE((*shot)->init(*setup.world, EntityId(i + 1), EntityMode::Master));
            shots.push_back(*shot);
            if (i >= lanes.size())
                ASSERT_TRUE(map.add_entity(*shot));
        }
        auto& motion = map.registry().motion();
        unsigned tick = 0;
        for (auto dt : {0.125f, 1.0f / 60, 0.0f, 0.0f, 0.0f, 0.125f, 0.125f, 0.125f, 0.125f, 0.125f,
                        0.125f}) {
            ++tick;
            if (tick == 7) {
                // Shrink a moving volley below the two-partition boundary.
                // The next stop and wake must not reuse pre-compaction targets.
                while (shots.size() > lanes.size() + 10003) {
                    auto& shot = shots.back();
                    ASSERT_EQ(map.remove_entity(shot->entity_id()), shot);
                    ASSERT_TRUE(shot->uninit());
                    shots.pop_back();
                }
            }
            if (tick == 8) {
                // Stop the dense population during an untracked step.
                for (auto const& shot : shots)
                    shot->movement_controller().set_velocity({});
            }
            if (tick == 5 || tick == 10) {
                // Wake the stationary lane, including its detached oracle.
                for (std::size_t i = 7; i < shots.size(); i += lanes.size())
                    shots[i]->movement_controller().set_velocity({3, -1});
            }
            ASSERT_TRUE(
                motion.prepare(dt, fixture.root().simulation_batches(), setup.world->geometry()));
            if (tick == 2) {
                for (std::size_t i = 9; i < shots.size(); i += lanes.size())
                    shots[i]->movement_controller().set_velocity({-12.125f, 4});
            }
            for (std::size_t i = 0; i < shots.size(); ++i) {
                auto const& shot = shots[i];
                ASSERT_TRUE(shot->update(dt, tick));
                if (i < lanes.size())
                    continue;
                auto const& oracle = shots[i % lanes.size()];
                EXPECT_EQ(shot->position(), oracle->position()) << i;
                EXPECT_EQ(shot->velocity(), oracle->velocity()) << i;
                auto& actual = shot->movement_controller();
                auto& reference = oracle->movement_controller();
                EXPECT_EQ(actual.on_ground(), reference.on_ground()) << i;
                EXPECT_EQ(actual.zero_g(), reference.zero_g()) << i;
                EXPECT_EQ(actual.is_colliding(), reference.is_colliding()) << i;
                EXPECT_EQ(actual.is_null_colliding(), reference.is_null_colliding()) << i;
                EXPECT_EQ(actual.is_collision_stuck(), reference.is_collision_stuck()) << i;
                EXPECT_EQ(actual.sticking_direction(), reference.sticking_direction()) << i;
                EXPECT_EQ(actual.liquid_percentage(), reference.liquid_percentage()) << i;
                EXPECT_EQ(actual.liquid_id(), reference.liquid_id()) << i;
                auto retired = shot->should_destroy();
                auto expected = oracle->should_destroy();
                ASSERT_TRUE(retired && expected);
                EXPECT_EQ(*retired, *expected) << i;
            }
        }
        // Keep adjacent coasting lanes around each changed lane. A live
        // environment change after preparation must win over the sampled
        // gravity and drag, independent of the worker count.
        MovementParameters passive;
        passive.gravityEnabled = true;
        passive.frictionEnabled = true;
        passive.airFriction = 2.f;
        passive.liquidFriction = 10.f;
        passive.liquidBuoyancy = 0.8f;
        auto& reference = shots.front()->movement_controller();
        auto& subject = shots[lanes.size()]->movement_controller();
        for (auto body : {std::ref(reference), std::ref(subject)}) {
            ASSERT_TRUE(body.get().apply_parameters(passive));
            body.get().set_position({400, 850});
            body.get().set_velocity({4, 1});
        }
        for (auto workers : {1u, 2u, 4u}) {
            ExecutionRuntime runtime("motion parity", workers);
            unsigned sampled = 0;
            constexpr float DT = 1.f / 60;
            auto prepare =
                EntityMap::MotionUpdate{DT, SimulationBatches(runtime), setup.world->geometry(),
                                        [&](Vec2F p,
                                            RectF) -> std::optional<MotionStorage::Sample> {
                                            ++sampled;
                                            if (workers == 2)
                                                return MotionStorage::Sample{999, 1};
                                            return MotionStorage::Sample{setup.world->gravity(p)
                                                                             .value(),
                                                                         0};
                                        }};
            ASSERT_TRUE(reference.tick_master(DT));
            auto updated = map.update_by_type(
                [&](EntityHandle, auto const& entity) -> std::expected<void, StarException> {
                    if (entity == shots[lanes.size()])
                        return subject.tick_master(DT);
                    return {};
                },
                prepare);
            ASSERT_TRUE(updated) << updated.error().what();
            EXPECT_EQ(sampled, 1u);
            EXPECT_EQ(subject.position(), reference.position());
            EXPECT_EQ(subject.velocity(), reference.velocity());
            EXPECT_TRUE(runtime.finish());
        }
        // Dense passive rows cross several rank words and an uneven range
        // boundary. Missing samples must not shift the next body's drag.
        {
            ExecutionRuntime runtime("passive rows", 4);
            constexpr float DT = 1.f / 60;
            constexpr std::size_t WET = 4353;
            auto start = lanes.size();
            auto reset = [&](MovementController& body, std::size_t i) {
                auto parameters = passive;
                parameters.airFriction = 1.f + float(i % 3);
                ASSERT_TRUE(body.apply_parameters(parameters));
                body.set_position({400, 850});
                body.set_velocity({4, 1});
            };
            for (std::size_t i = 0; i < 3; ++i) {
                auto& body = shots[i]->movement_controller();
                reset(body, i);
                ASSERT_TRUE(body.tick_master(DT));
            }
            for (std::size_t i = 0; i < WET; ++i)
                reset(shots[start + i]->movement_controller(), i);
            unsigned index = 0;
            EntityMap::MotionUpdate
                update{DT, SimulationBatches(runtime), setup.world->geometry(),
                       [&](Vec2F p, RectF) -> std::optional<MotionStorage::Sample> {
                           auto i = index++;
                           if (i % 65 == 63 || i % 65 == 64)
                               return {};
                           return MotionStorage::Sample{setup.world->gravity(p).value(), 0};
                       }};
            ASSERT_TRUE(map.update_by_type(
                [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                    auto i = std::size_t(handle.id) - 1;
                    if (i >= start && i < start + WET)
                        return shots[i]->movement_controller().tick_master(DT);
                    return {};
                },
                update));
            EXPECT_EQ(index, WET);
            for (std::size_t i = 0; i < WET; ++i) {
                EXPECT_EQ(shots[start + i]->position(), shots[i % 3]->position()) << i;
                EXPECT_EQ(shots[start + i]->velocity(), shots[i % 3]->velocity()) << i;
            }

            // Nested preparation can release every plan while the owner is
            // sampling. Neither earlier nor later rows may see its stale inputs.
            reset(reference, 0);
            reset(subject, 0);
            ASSERT_TRUE(reference.tick_master(DT));
            index = 0;
            update.sample = [&](Vec2F, RectF) -> std::optional<MotionStorage::Sample> {
                if (++index == 65)
                    EXPECT_TRUE(motion.prepare(DT, {}, setup.world->geometry()));
                return MotionStorage::Sample{999.f, 1.f};
            };
            ASSERT_TRUE(map.update_by_type(
                [&](EntityHandle, auto const& entity) -> std::expected<void, StarException> {
                    if (entity == shots[start])
                        return subject.tick_master(DT);
                    return {};
                },
                update));
            EXPECT_EQ(index, 65u);
            EXPECT_EQ(subject.position(), reference.position());
            EXPECT_EQ(subject.velocity(), reference.velocity());
            EXPECT_TRUE(runtime.finish());
        }
        // A queued shape can move across activity words when an earlier
        // entity retires. Do not clear the adjacent word or keep a dead row.
        (void)motion.column<MotionScalar::Right>();
        auto first = lanes.size();
        for (auto i : {first + 63, first + 64, shots.size() - 1}) {
            auto& body = shots[i]->movement_controller();
            body.set_rotation(0);
            body.set_collision_poly(PolyF(RectF(-1, -1, float(i), 2)));
        }
        struct Display {
            float speed = 0;
        };
        auto& registry = map.registry();
        auto last = map.handle(shots.back()->entity_id());
        auto adjacent = map.handle(shots[first + 64]->entity_id());
        ASSERT_TRUE(registry.ensure<Display>(last));
        registry.refresh_speeds<Display, &Display::speed>();
        shots.back()->movement_controller().set_velocity({3, 4});
        shots[first + 64]->movement_controller().set_velocity({0, 2});
        ASSERT_TRUE(map.remove_entity(shots[first + 63]->entity_id()));
        auto right = motion.column<MotionScalar::Right>();
        EXPECT_EQ(right[63], float(shots.size() - 1));
        EXPECT_EQ(right[64], float(first + 64));
        registry.refresh_speeds<Display, &Display::speed>();
        EXPECT_FLOAT_EQ(registry.get<Display>(last)->get().speed, 5);
        EXPECT_TRUE(motion.revisions()[64].changed(MotionChange::Velocity));
        ASSERT_TRUE(registry.ensure<Display>(adjacent));
        registry.refresh_speeds<Display, &Display::speed>();
        EXPECT_FLOAT_EQ(registry.get<Display>(adjacent)->get().speed, 2);
        EXPECT_FALSE(motion.revisions()[63].changed(MotionChange::Velocity));
        EXPECT_FALSE(motion.revisions()[64].changed(MotionChange::Velocity));
        auto version = motion.revisions()[63].version;
        ASSERT_TRUE(registry.erase<Display>(last));
        ASSERT_TRUE(registry.each_registered<Display>([](Entity&, Display&) {}));
        registry.refresh_speeds<Display, &Display::speed>(fixture.root().simulation_batches());
        EXPECT_FLOAT_EQ(registry.get<Display>(last)->get().speed, 5);
        EXPECT_EQ(motion.revisions()[63].version, version);
        auto vx = motion.column<MotionScalar::Vx>();
        auto vy = motion.column<MotionScalar::Vy>();
        for (std::size_t i = 0; i < motion.handles().size(); ++i) {
            auto display = registry.get<Display>(motion.handles()[i]);
            ASSERT_TRUE(display);
            EXPECT_FLOAT_EQ(display->get().speed, Vec2F(vx[i], vy[i]).magnitude());
        }
    });

const GameTestRegistration PROJECTILE_FLIGHT_BATCH(
    "ProjectileLifecycle", "BatchedFlightMatchesDetachedAcrossSeamAndSlotReuse",
    [](GameTest& fixture) {
        SnapshotWorld setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto database = fixture.root().content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        EntityMap map({2048, 2048}, 1, 4096);
        Json settings = JsonObject{{"scripts", JsonArray{}},
                                   {"periodicActions", JsonArray{}},
                                   {"timeToLive", 0.75f},
                                   {"piercing", false},
                                   {"acceleration", 4.0f},
                                   {"movementSettings", JsonObject{{"collisionEnabled", false},
                                                                   {"gravityEnabled", false},
                                                                   {"frictionEnabled", false},
                                                                   {"maxMovementPerStep", 0.25f}}}};
        std::vector<std::shared_ptr<Projectile>> shots;
        auto cleanup = make_scope_exit([&] {
            for (auto const& shot : shots) {
                if (map.entity(shot->entity_id()) == shot)
                    map.remove_entity(shot->entity_id());
                EXPECT_TRUE(shot->uninit());
            }
        });
        auto add = [&](EntityId id, bool indexed,
                       EntityMode mode = EntityMode::Master) -> std::expected<void, StarException> {
            auto shot = (*database)->create_projectile("grenade", settings);
            if (!shot)
                return std::unexpected(std::move(shot.error()));
            (*shot)->set_initial_position({2047.75f, 800});
            (*shot)->set_initial_velocity({4, 2});
            if (auto result = (*shot)->init(*setup.world, id, mode); !result)
                return result;
            shots.push_back(*shot);
            if (indexed)
                return map.add_entity(*shot);
            return {};
        };
        // Keep the accelerated case above the two-partition threshold.
        ASSERT_TRUE(add(4096, false));
        for (EntityId id = 1; id <= 2049; ++id)
            ASSERT_TRUE(add(id, true));
        auto& motion = map.registry().motion();
        auto scalar = shots.front();
        auto batched = shots.back();
        batched->set_power_multiplier(3.5f);
        // A replica has motion but no authoritative flight. Removing an
        // earlier master must therefore move different owners in each pool.
        ASSERT_TRUE(add(2050, true, EntityMode::Slave));
        auto replica = shots.back();
        constexpr float DT = 0.25f;
        for (unsigned tick = 1; tick <= 3; ++tick) {
            ASSERT_TRUE(
                motion.prepare(DT, fixture.root().simulation_batches(), setup.world->geometry()));
            if (tick == 1) {
                // An earlier hit wins. Reusing a motion plan must not freeze
                // the clock or replay the same accelerated velocity.
                auto& hit = *shots[64];
                ASSERT_TRUE(hit.hit_other(3999, DamageRequest{}));
                ASSERT_TRUE(hit.update(DT, tick));
                EXPECT_EQ(hit.should_destroy(), true);
                auto& changed = *shots[65];
                ASSERT_TRUE(changed.update(0.5f, tick));
                EXPECT_EQ(changed.should_destroy(), false);
                ASSERT_TRUE(changed.update(DT, tick));
                EXPECT_EQ(changed.should_destroy(), true);
                auto& repeated = *shots[66];
                ASSERT_TRUE(add(4095, false));
                auto oracle = shots.back();
                for (unsigned turn = 1; turn <= 3; ++turn) {
                    ASSERT_TRUE(repeated.update(DT, turn));
                    ASSERT_TRUE(oracle->update(DT, turn));
                    EXPECT_EQ(repeated.velocity(), oracle->velocity());
                    EXPECT_EQ(repeated.position(), oracle->position());
                    EXPECT_EQ(repeated.should_destroy(), turn == 3);
                }
            }
            if (tick == 2) {
                for (auto const& shot : {batched, scalar})
                    shot->movement_controller().set_velocity({-5, 1});
            }
            if (tick == 3) {
                auto retired = map.remove_entity(1);
                ASSERT_EQ(retired, shots[1]);
                ASSERT_TRUE(add(1, true));
                shots[1]->set_power_multiplier(9);
                EXPECT_FLOAT_EQ(batched->power_multiplier(), 3.5f);
                EXPECT_FLOAT_EQ(shots.back()->power_multiplier(), 1);
            }
            ASSERT_TRUE(scalar->update(DT, tick));
            ASSERT_TRUE(batched->update(DT, tick));
            EXPECT_EQ(batched->position(), scalar->position());
            EXPECT_EQ(batched->velocity(), scalar->velocity());
            if (tick == 1)
                EXPECT_LT(batched->position()[0], 2);
            auto dead = batched->should_destroy();
            ASSERT_TRUE(dead);
            EXPECT_EQ(*dead, tick == 3);
        }
        ASSERT_TRUE(map.remove_entity(2050));
        ASSERT_TRUE(map.remove_entity(2049));
        EXPECT_FLOAT_EQ(replica->power_multiplier(), 1);
        EXPECT_FLOAT_EQ(batched->power_multiplier(), 3.5f);
        auto detached = batched->should_destroy();
        ASSERT_TRUE(detached && *detached);
        auto replacement = shots.back()->should_destroy();
        ASSERT_TRUE(replacement && !*replacement);
    });

const GameTestRegistration TRACKED_ORIGIN(
    "ProjectileLifecycle", "TracksWrappedSourceButNotReusedId", [](GameTest& fixture) {
        SnapshotWorld setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "open tracking world"))
            return;
        auto database = fixture.root().content().get<ProjectileDatabase>();
        if (!fixture.check(bool(database), "open projectile database"))
            return;
        Json settings = JsonObject{{"scripts", JsonArray{}},
                                   {"periodicActions", JsonArray{}},
                                   {"speed", 0},
                                   {"movementSettings", JsonObject{{"collisionEnabled", false},
                                                                   {"gravityEnabled", false}}}};
        auto spawn =
            [&](float x, EntityId id,
                EntityId track) -> std::expected<std::shared_ptr<Projectile>, StarException> {
            auto projectile = (*database)->create_projectile("grenade", settings);
            if (!projectile)
                return std::unexpected(std::move(projectile.error()));
            (*projectile)->set_initial_position({x, 1024});
            (*projectile)->set_initial_velocity({});
            if (track != NULL_ENTITY_ID)
                (*projectile)->set_source_entity(track, true);
            if (auto added = setup.world->add_entity(*projectile, id); !added)
                return std::unexpected(std::move(added.error()));
            return projectile;
        };
        auto origin = spawn(2047.75f, 4242, NULL_ENTITY_ID);
        auto follower = spawn(20, 4243, 4242);
        if (!fixture.check(origin && follower, "add source and tracking projectile"))
            return;
        (*origin)->set_initial_position({0.25f, 1024});
        if (!fixture.check((*follower)->update(1.0f / 60, 1) &&
                               (*follower)->position() == Vec2F(20.5f, 1024),
                           "crossing a seam carries the follower by half a tile"))
            return;
        if (!fixture.check(bool(setup.world->remove_entity(4242, false)), "retire original source"))
            return;
        auto replacement = spawn(600, 4242, NULL_ENTITY_ID);
        if (!fixture.check(replacement && (*follower)->update(1.0f / 60, 2) &&
                               (*follower)->position() == Vec2F(20.5f, 1024),
                           "an unrelated entity reusing the ID does not carry the projectile"))
            return;
        (*follower)->set_source_entity(4242, true);
        (*replacement)->set_initial_position({601, 1024});
        fixture.check((*follower)->update(1.0f / 60, 3) &&
                          (*follower)->position() == Vec2F(21.5f, 1024),
                      "explicitly selecting the replacement starts tracking its motion");
    });

const GameTestRegistration PROJECTILE_REMOTE_COMBAT(
    "ProjectileLifecycle", "RemoteShotRoutesOneHitAndOneDamageToDistinctOwners",
    [](GameTest& fixture) {
        SnapshotWorld setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto& server = *setup.world;
        constexpr ConnectionId SHOOTER = MIN_CLIENT_CONNECTION_ID, VICTIM = SHOOTER + 1;
        Vec2F const center(1024, 1024);
        NetCompatibilityRules rules;
        auto disconnect = make_scope_exit([&] {
            for (auto id : server.client_ids())
                EXPECT_TRUE(server.remove_client(id));
        });
        for (auto client : {SHOOTER, VICTIM}) {
            auto joined =
                server.add_client(client, SpawnTargetPosition(center), true, false, rules);
            ASSERT_TRUE(joined && *joined);
            ASSERT_TRUE(
                server.handle_incoming_packets(client,
                                               {std::make_shared<WorldStartAcknowledgePacket>()}));
        }
        auto publish = [&](ConnectionId owner, Entity& entity,
                           ByteArray store) -> std::expected<void, StarException> {
            auto state = entity.write_net_state(0, rules);
            if (!state)
                return std::unexpected(std::move(state.error()));
            auto space = connection_entity_space(owner);
            if (!space)
                return std::unexpected(std::move(space.error()));
            return server
                .handle_incoming_packets(owner,
                                         {std::make_shared<EntityCreatePacket>(entity.entity_type(),
                                                                               std::move(store),
                                                                               std::move(
                                                                                   state->first),
                                                                               space->first)});
        };
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        ASSERT_TRUE((*player)->set_name("Remote target"));
        ASSERT_TRUE((*player)->finalize_creation());
        (*player)->movement_controller().set_position(center);
        auto playerStore = (*player)->net_store(rules);
        ASSERT_TRUE(playerStore);
        ASSERT_TRUE(publish(VICTIM, **player, std::move(*playerStore)));
        auto database = fixture.root().content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        auto shot =
            (*database)->create_projectile("grenade", JsonObject{{"onlyHitTerrain", false},
                                                                 {"rayCheckToSource", false},
                                                                 {"damageType", "Damage"},
                                                                 {"power", 7},
                                                                 {"powerMultiplier", 3},
                                                                 {"scripts", JsonArray{}},
                                                                 {"periodicActions", JsonArray{}},
                                                                 {"timeToLive", 10}});
        ASSERT_TRUE(shot) << shot.error().what();
        (*shot)->set_initial_position(center);
        (*shot)->set_initial_velocity({});
        (*shot)->set_damage_team(EntityDamageTeam(TeamType::Indiscriminate));
        auto store = (*shot)->net_store(rules);
        ASSERT_TRUE(store);
        ASSERT_TRUE(publish(SHOOTER, **shot, std::move(*store)));
        auto tick = server.update(1.0f / 60);
        ASSERT_TRUE(tick) << tick.error().what();
        for (auto owner : {SHOOTER, VICTIM}) {
            auto packets = server.get_outgoing_packets(owner);
            ASSERT_TRUE(packets);
            unsigned routed = 0;
            auto check = [&](auto const& event) {
                EXPECT_EQ(event.causingEntityId, connection_entity_space(SHOOTER)->first);
                EXPECT_EQ(event.targetEntityId, connection_entity_space(VICTIM)->first);
                EXPECT_EQ(event.damageRequest.damage, 21.0f);
                ++routed;
            };
            for (auto const& packet : *packets) {
                if (auto hit = as<HitRequestPacket>(packet)) {
                    EXPECT_EQ(owner, SHOOTER);
                    check(hit->remoteHitRequest);
                } else if (auto damage = as<DamageRequestPacket>(packet)) {
                    EXPECT_EQ(owner, VICTIM);
                    check(damage->remoteDamageRequest);
                }
            }
            EXPECT_EQ(routed, 1u);
        }
    });

const GameTestRegistration TRANSIENT_SNAPSHOTS(
    "EntitySnapshot", "TransientStateRestoresWithoutConsumingReplication", [](GameTest& fixture) {
        SnapshotWorld setup;
        auto initialized = setup.init(fixture.root());
        ASSERT_TRUE(initialized) << initialized.error().what();
        // Projectile::init deliberately clears a source that is absent from its
        // world. Keep a real source alive so the net_store assertion is meaningful.
        auto sourceDescriptor = ItemDescriptor::create("dirtmaterial", 1);
        ASSERT_TRUE(sourceDescriptor) << sourceDescriptor.error().what();
        auto source =
            ItemDrop::create_randomized_drop(fixture.root(), *sourceDescriptor, Vec2F(1024, 1024));
        ASSERT_TRUE(source) << source.error().what();
        ASSERT_TRUE(setup.world->add_entity(*source, 4242));
        auto database = fixture.root().content().get<ProjectileDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto projectile =
            (*database)->create_projectile("grenade", JsonObject{{"actionOnReap", JsonArray{}},
                                                                 {"actionOnHit", JsonArray{}}});
        ASSERT_TRUE(projectile) << projectile.error().what();
        (*projectile)->set_initial_position(Vec2F(1024, 1024));
        (*projectile)->set_initial_velocity(Vec2F(3, 5));
        (*projectile)->set_source_entity(4242, false);
        Plant::PlantPiece piece;
        piece.image = "/items/materials/dirt.png";
        piece.spaces.add(Vec2I(0, 0));
        piece.structuralSegment = true;
        piece.kind = Plant::PlantPieceKind::Stem;
        auto plantDrop = PlantDrop::create(fixture.root(), {piece}, Vec2F(1028, 1024), Vec2F(1, 0),
                                           "Snapshot plant piece", false, JsonObject{},
                                           JsonObject{}, JsonObject{}, true, 0.25f);
        ASSERT_TRUE(plantDrop) << plantDrop.error().what();
        auto factory = fixture.root().content().get<EntityFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        EXPECT_FALSE((*factory)->disk_store_entity({}));
        EXPECT_FALSE((*factory)->net_store_entity({}));
        NetCompatibilityRules rules;
        for (std::shared_ptr<Entity> const& entity :
             {std::shared_ptr<Entity>(*projectile), std::shared_ptr<Entity>(*plantDrop)}) {
            SCOPED_TRACE(static_cast<unsigned>(entity->entity_type()));
            ASSERT_TRUE(setup.world->add_entity(entity));
            EXPECT_FALSE((*factory)->disk_store_entity(entity));
            auto disk = (*factory)->disk_load_entity(entity->entity_type(), JsonObject{});
            ASSERT_FALSE(disk);
            ASSERT_TRUE(disk.error().diagnostic_summary()->entity);
            EXPECT_EQ(disk.error().diagnostic_summary()->entity->stage, "diskLoad");
            EXPECT_EQ(disk.error().diagnostic_summary()->entity->type,
                      entity->entity_type() == EntityType::Projectile ? "projectile" : "plantDrop");
            EXPECT_FALSE(disk.error().diagnostic_summary()->entity->id);
            auto baseline = entity->write_net_state(0, rules);
            ASSERT_TRUE(baseline) << baseline.error().what();
            auto result = snapshot(setup, entity->entity_id());
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(result->get<String>("format"), String("net"));
            EXPECT_EQ(result->get<String>("authority"), String("master"));
            EXPECT_EQ(result->get<bool>("complete"), false);
            auto data = result->get("data");
            ASSERT_TRUE(data);
            EXPECT_EQ(data->get<String>("encoding"), String("base64"));
            EXPECT_EQ(data->get<std::uint64_t>("compatibilityVersion"), rules.version());
            EXPECT_EQ(data->get<std::uint64_t>("netStateVersion"), baseline->second);
            auto store = data->get<String>("netStore");
            auto state = data->get<String>("netState");
            ASSERT_TRUE(store);
            ASSERT_TRUE(state);
            ASSERT_FALSE(store->empty());
            ASSERT_FALSE(state->empty());
            auto decodedState = base64_decode(state->utf8());
            EXPECT_EQ(decodedState, baseline->first);
            auto restored = (*factory)->net_load_entity(entity->entity_type(),
                                                        base64_decode(store->utf8()), rules);
            ASSERT_TRUE(restored) << restored.error().what();
            ASSERT_TRUE((*restored)->read_net_state(decodedState, 0.f, rules));
            EXPECT_EQ((*restored)->position(), entity->position());
            if (auto restoredProjectile = as<Projectile>(*restored))
                EXPECT_EQ(restoredProjectile->source_entity(), 4242);
            else
                EXPECT_EQ((*restored)->description(), String("Snapshot plant piece"));
            EXPECT_EQ(snapshot(setup, entity->entity_id()), *result);
            auto noChange = entity->write_net_state(baseline->second, rules);
            ASSERT_TRUE(noChange) << noChange.error().what();
            EXPECT_TRUE(noChange->first.empty());
            EXPECT_EQ(noChange->second, baseline->second);

            auto mobile = as<MobileEntity>(entity);
            ASSERT_TRUE(mobile);
            mobile->movement_controller().set_position(Vec2F(1035, 1041));
            auto movedSnapshot = snapshot(setup, entity->entity_id());
            ASSERT_TRUE(movedSnapshot) << movedSnapshot.error().what();
            auto movedData = movedSnapshot->get("data");
            ASSERT_TRUE(movedData);
            EXPECT_EQ(movedData->get<std::uint64_t>("netStateVersion"), baseline->second);
            auto movedState = movedData->get<String>("netState");
            ASSERT_TRUE(movedState);
            ASSERT_TRUE((*restored)->read_net_state(base64_decode(movedState->utf8()), 0.f, rules));
            EXPECT_EQ((*restored)->position(), entity->position());
            auto delta = entity->write_net_state(baseline->second, rules);
            ASSERT_TRUE(delta) << delta.error().what();
            EXPECT_FALSE(delta->first.empty());
            EXPECT_EQ(delta->second, baseline->second + 1);
            ASSERT_TRUE((*restored)->read_net_state(baseline->first, 0.f, rules));
            ASSERT_TRUE((*restored)->read_net_state(delta->first, 0.f, rules));
            EXPECT_EQ((*restored)->position(), entity->position());
        }
    });
}  // namespace
