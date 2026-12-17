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
import star.simulation_batches;
import star.movement_controller_lua_bindings;
import star.net_element;
import star.data_stream_devices;
import star.poly;
import star.rect;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.item;
import star.item_descriptor;
import star.item_drop;
import star.json;
import star.json_extra;
import star.list;
import star.lua;
import star.lua_root;
import star.mobile_entity;
import star.movement_controller;
import star.net_compatibility;
import star.net_packets;
import star.plant;
import star.plant_drop;
import star.player;
import star.player_factory;
import star.projectile;
import star.projectile_database;
import star.root;
import star.set;
import star.string;
import star.vector;
import star.versioning_database;
import star.world_lua_bindings;
import star.world_server;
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
        if (!fixture.check(stored && stored->get_bool("eternal") == true &&
                               stored->get_string("mode") == "Intangible",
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
        if (!fixture.check(bool(drop.update(1.0f / 60, 2)), "advance drop after controller change"))
            return;
        auto const& current = controller.parameters();
        fixture.check(current.gravityEnabled == true && current.collisionEnabled == true &&
                          current.maxMovementPerStep == 2.0f,
                      "drop restores gravity and collision without resetting unrelated movement "
                      "settings");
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
        EXPECT_EQ(result->get_string("schema"), String("asterbound.entitySnapshot"));
        EXPECT_EQ(result->get_int("schemaVersion"), 1);
        EXPECT_EQ(result->get_string("type"), String("itemDrop"));
        EXPECT_EQ(result->get_int("entityId"), (*drop)->entity_id());
        EXPECT_EQ(result->get("position"), json_from_vec2f((*drop)->position()));
        EXPECT_EQ(result->get_string("authority"), String("master"));
        EXPECT_EQ(result->get_bool("complete"), true);
        EXPECT_EQ(result->get_string("format"), String("disk"));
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
        EXPECT_EQ(result->get_string("type"), String("player"));
        EXPECT_EQ(result->get_string("authority"), String("replica"));
        EXPECT_EQ(result->get_bool("complete"), false);
        EXPECT_EQ(result->get_string("format"), String("disk"));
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
        EXPECT_EQ(properties->get_string("snapshotLocalReplicaMarker"), String("retained"));
        auto warnings = result->get_array("warnings");
        ASSERT_TRUE(warnings);
        ASSERT_FALSE(warnings->empty());
        bool unsynchronizedWarning = false;
        for (auto const& warning : *warnings) {
            auto text = warning.to_string();
            ASSERT_TRUE(text);
            auto contains = text->contains("not synchronized");
            ASSERT_TRUE(contains) << contains.error().what();
            unsynchronizedWarning |= *contains;
        }
        EXPECT_TRUE(unsynchronizedWarning);
        EXPECT_EQ(remote->disk_store(), *localDisk);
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
            ASSERT_TRUE(registry.motion().prepare(0.25f, fixture.root().simulation_batches()));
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
            EXPECT_FALSE((*factory)->disk_load_entity(entity->entity_type(), JsonObject{}));
            auto baseline = entity->write_net_state(0, rules);
            ASSERT_TRUE(baseline) << baseline.error().what();
            auto result = snapshot(setup, entity->entity_id());
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(result->get_string("format"), String("net"));
            EXPECT_EQ(result->get_string("authority"), String("master"));
            EXPECT_EQ(result->get_bool("complete"), false);
            auto data = result->get("data");
            ASSERT_TRUE(data);
            EXPECT_EQ(data->get_string("encoding"), String("base64"));
            EXPECT_EQ(data->get_uint("compatibilityVersion"), rules.version());
            EXPECT_EQ(data->get_uint("netStateVersion"), baseline->second);
            auto store = data->get_string("netStore");
            auto state = data->get_string("netState");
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
            EXPECT_EQ(movedData->get_uint("netStateVersion"), baseline->second);
            auto movedState = movedData->get_string("netState");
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
