#include "gtest/gtest.h"

import std;
import star.format;
import star.game_test;
import star.entity_map;
import star.projectile;
import star.projectile_database;
import star.simulation_batches;
import star.execution;
import star.root;
import star.file;
import star.algorithm;
import star.movement_controller;
import star.actor_movement_controller;
import star.string;
import star.json;
import star.player;
import star.npc;
import star.npc_database;
import star.monster;
import star.monster_database;
import star.test_player_world;
import star.world_server;
import star.world_tiles;
import star.material_database;
import star.material_types;
import star.liquid_types;
import star.tile_modification;
import star.collision_block;
import star.game_types;
import star.poly;
import star.rect;
import star.vector;
import star.line;

using namespace Star;

const GameTestRegistration MOVEMENT_JSON(
    "MovementController", "PreservesReadOnlyBounceAndNullPolicies", [](GameTest&) {
        auto params = MovementParameters::create(
            JsonObject{{"bounceFactor", 0.5f}, {"stopOnFirstBounce", false}});
        ASSERT_TRUE(params);
        EXPECT_EQ(params->bounceFactor, 0.5f);
        auto stored = params->to_json();
        ASSERT_TRUE(stored);
        EXPECT_FALSE(stored->get("bounceFactor"));
        auto restored = MovementParameters::create(*stored);
        ASSERT_TRUE(restored);
        EXPECT_FALSE(restored->bounceFactor);
        EXPECT_EQ(restored->stopOnFirstBounce, false);

        EXPECT_TRUE(MovementParameters::create(Json{}));
        EXPECT_TRUE(ActorMovementModifiers::create(Json{}));
        EXPECT_FALSE(ActorJumpProfile::create(Json{}));
        auto jump = ActorJumpProfile::create(JsonObject{{"jumpSpeed", Json{}}, {"autoJump", false}});
        ASSERT_TRUE(jump);
        auto speed = jump->to_json().get("jumpSpeed");
        ASSERT_TRUE(speed);
        EXPECT_TRUE(speed->is_null());
        EXPECT_EQ(jump->autoJump, false);
    });

const GameTestRegistration SHARED_ACTOR_MOTOR(
    "MovementController", "RegisteredHostsAgreeAcrossControlEdgesAndMediumChanges",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(File::create_directory(File::relative_to(*directory, "assets")));
        auto root = headless_player_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        PlayerWorldContext setup;
        ASSERT_TRUE(setup.init(**root, Vec2F(1024, 1024)));
        auto& world = *setup.world;
        ASSERT_TRUE(world.generate_region({1008, 1008, 1040, 1040}));
        ASSERT_TRUE(world.set_dungeon_gravity(NO_DUNGEON_ID, 32.f));
        ASSERT_TRUE(world.set_liquid({1026, 1024}, LiquidId(1), 0.5f, 1));
        auto monsters = (*root)->content().get<MonsterDatabase>();
        auto npcs = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(monsters && npcs);
        auto variant =
            (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(variant);
        auto monster = (*monsters)->create_monster(std::move(*variant), 1);
        ASSERT_TRUE(monster);
        auto villager = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(villager);
        villager->scripts.clear();
        auto npc = (*npcs)->create_npc(std::move(*villager));
        ASSERT_TRUE(npc);
        (*npc)->set_position({1024, 1024});
        (*monster)->set_position({1024, 1024});
        ASSERT_TRUE(world.add_entity(*npc, 71));
        ASSERT_TRUE(world.add_entity(*monster, 72));

        ActorMovementParameters params;
        params.mass = 1;
        params.standingPoly = PolyF{};
        params.crouchingPoly = PolyF{};
        params.collisionEnabled = false;
        params.frictionEnabled = false;
        params.gravityEnabled = false;
        params.gravityMultiplier = 1;
        params.airBuoyancy = 0;
        params.liquidBuoyancy = 1;
        params.speedLimit = 16;
        params.maxMovementPerStep = 0;
        params.fallThroughSustainFrames = 2;
        params.minimumLiquidPercentage = 0.25f;
        params.liquidImpedance = 0.5f;
        params.walkSpeed = 4;
        params.flySpeed = 8;
        params.airForce = 256;
        params.liquidForce = 256;
        params.airJumpProfile.jumpSpeed = 8;
        params.airJumpProfile.jumpInitialPercentage = 0.5f;
        params.airJumpProfile.jumpHoldTime = 0.125f;
        params.airJumpProfile.jumpControlForce = 16;
        params.airJumpProfile.autoJump = false;
        params.airJumpProfile.reJumpDelay = 0;
        params.airJumpProfile.multiJump = true;
        constexpr float DT = 0.125f;
        for (auto host : {std::ref(setup.player->movement_controller()),
                          std::ref((*npc)->movement_controller()),
                          std::ref((*monster)->movement_controller())}) {
            auto& actor = host.get();
            actor.clear_controls();
            actor.reset_base_modifiers();
            ASSERT_TRUE(actor.reset_base_parameters(params));
            actor.set_timestep(DT);
            actor.set_position({1024, 1024});
            actor.set_velocity({0, -20});
            EXPECT_EQ(actor.velocity(), Vec2F(0, -16));
            actor.set_velocity({});
            actor.control_acceleration({160, 0});
            actor.control_force({-32, 0});
            actor.control_approach_velocity({10, 0}, 8);
            actor.control_approach_x_velocity(4, 8);
            actor.control_approach_velocity_along_angle(0, -8, 64, true);
            ASSERT_TRUE(actor.tick_master(DT));
            // Clamp after acceleration, then integrate force, vector and axial controls.
            EXPECT_EQ(actor.velocity(), Vec2F(10, 0));
            EXPECT_EQ(actor.position(), Vec2F(1025.25f, 1024));
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_EQ(actor.velocity(), Vec2F(10, 0));
            EXPECT_FLOAT_EQ(actor.liquid_percentage(), 0.5f);
            EXPECT_FALSE(actor.liquid_movement());

            // Control sees the previous immersion; drag and gravity see the endpoint.
            actor.control_move(Direction::Left, false);
            actor.control_fly({1, 0});
            actor.control_face(Direction::Left);
            ActorMovementParameters wet;
            wet.gravityEnabled = true;
            wet.frictionEnabled = true;
            wet.airFriction = 2;
            actor.control_parameters(wet);
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_TRUE(actor.flying() && actor.liquid_movement());
            EXPECT_EQ(actor.moving_direction(), Direction::Right);
            EXPECT_EQ(actor.facing_direction(), Direction::Left);
            EXPECT_FLOAT_EQ(actor.x_position(), 1027.25f);
            EXPECT_FLOAT_EQ(actor.liquid_percentage(), 0);
            EXPECT_EQ(actor.velocity(), Vec2F(4.5f, -3.f));

            actor.set_position({1031, 1024});
            actor.set_velocity({});
            actor.control_move(Direction::Left, false);
            actor.control_jump();
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_TRUE(actor.jumping() && !actor.flying() && !actor.liquid_movement());
            EXPECT_EQ(actor.velocity(), Vec2F(-4, 4));
            actor.control_jump();
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_NEAR(actor.y_velocity(), 6.f, 0.00001f);
            actor.control_jump();
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_FALSE(actor.jumping());
            EXPECT_NEAR(actor.y_velocity(), 6.f, 0.00001f);
            ActorMovementModifiers suppressed;
            suppressed.movementSuppressed = true;
            actor.control_modifiers(suppressed);
            actor.control_jump(true);
            actor.control_fly({0, -1});
            actor.control_down();
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_FALSE(actor.flying() || actor.jumping());
            EXPECT_FALSE(*actor.parameters().ignorePlatformCollision);
            actor.control_jump();
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_NEAR(actor.y_velocity(), 10.f, 0.00001f);

            // Reusing a wet footprint must not pin the gravity of a previous turn.
            for (auto gravity : {32.f, 0.f, -32.f}) {
                ASSERT_TRUE(world.set_dungeon_gravity(NO_DUNGEON_ID, gravity));
                actor.set_velocity({1, 0});
                actor.set_position({1026.25f, 1024.25f});
                ActorMovementParameters drift;
                drift.gravityEnabled = true;
                actor.control_parameters(drift);
                ASSERT_TRUE(actor.tick_master(DT));
                EXPECT_EQ(actor.zero_g(), gravity == 0);
                EXPECT_FLOAT_EQ(actor.y_velocity(), -gravity * DT * 0.5f);
            }
            ASSERT_TRUE(world.set_dungeon_gravity(NO_DUNGEON_ID, 32.f));

            ActorMovementParameters swim;
            swim.liquidJumpProfile.jumpSpeed = 6;
            swim.liquidJumpProfile.jumpInitialPercentage = 1;
            swim.liquidJumpProfile.multiJump = true;
            actor.control_parameters(swim);
            actor.set_velocity({});
            actor.control_jump();
            actor.control_move(Direction::Right, false);
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_TRUE(actor.jumping() && actor.liquid_movement());
            EXPECT_EQ(actor.velocity(), Vec2F(3, 4.5f));
        }
    });

// Exercise the real WorldServer collision query and tickMaster consumer rather
// than a local solver or a fake World. The ephemeral storage cannot touch saves.
const GameTestRegistration MOVEMENT_TERRAIN_CONTACT_PRESERVES_POSITION_AND_VELOCITY(
    "MovementController", "TerrainContactPreservesPositionAndVelocity", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        world->set_spawning_enabled(false);
        world->set_tile_protection_enabled(false);
        Vec2I origin(1024, 1024);
        ASSERT_TRUE(
            world->generate_region(RectI::with_size(origin - Vec2I(16, 16), Vec2I(40, 40))));
        ASSERT_TRUE(world->set_dungeon_gravity(NO_DUNGEON_ID, 60.0f));
        // Material placement marks constructed tiles with construction_dungeon_id.
        // gravity() rounds the final position, so the corner can sample the wall
        // rather than the neighboring empty tile. Keep both domain gravities fixed.
        ASSERT_TRUE(world->set_dungeon_gravity(CONSTRUCTION_DUNGEON_ID, 60.0f));
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();

        auto place = [&](Vec2I position,
                         TileCollisionOverride collision) -> std::expected<void, StarException> {
            auto tile = world->modify_server_tile(position, true);
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            if (!*tile)
                return std::unexpected(StarException("Movement fixture tile is unavailable"));
            (*tile)->get().background = STRUCTURE_MATERIAL_ID;
            auto placed = world->force_modify_tile(position,
                                                   PlaceMaterial{TileLayer::Foreground, *dirt,
                                                                 MaterialHue(0), collision},
                                                   true);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
            if (!*placed)
                return std::unexpected(
                    StarException("Movement fixture material placement was rejected"));
            return {};
        };
        for (int x = 0; x <= 8; ++x)
            ASSERT_TRUE(place(origin + Vec2I(x, 0), TileCollisionOverride::Block));
        for (int y = 1; y <= 8; ++y)
            ASSERT_TRUE(place(origin + Vec2I(8, y), TileCollisionOverride::Block));
        ASSERT_TRUE(place(origin + Vec2I(2, 3), TileCollisionOverride::Platform));

        // A ray starting inside the floor must replace farther edge hits with
        // distance zero and discard their normals, even when visiting in tile order.
        auto inside = Vec2F(origin) + Vec2F(4.25f, 0.75f);
        auto above = Vec2F(origin) + Vec2F(4.25f, 2.0f);
        auto hit = world->line_collision(Line2F(inside, above));
        ASSERT_TRUE(hit) << hit.error().what();
        ASSERT_TRUE(*hit);
        EXPECT_EQ((*hit)->first, inside);
        EXPECT_FALSE((*hit)->second);
        hit = world->line_collision(Line2F(above, inside));
        ASSERT_TRUE(hit) << hit.error().what();
        ASSERT_TRUE(*hit);
        EXPECT_EQ((*hit)->first, Vec2F(origin) + Vec2F(4.25f, 1.0f));
        ASSERT_TRUE((*hit)->second);
        EXPECT_FLOAT_EQ((*(*hit)->second)[0], 0.0f);
        EXPECT_FLOAT_EQ((*(*hit)->second)[1], 1.0f);
        auto pointHit = world->point_collision(inside);
        ASSERT_TRUE(pointHit) << pointHit.error().what();
        EXPECT_TRUE(*pointHit);
        auto empty = world->poly_collision(PolyF(RectF::with_size(above, {0.25f, 0.25f})));
        ASSERT_TRUE(empty) << empty.error().what();
        EXPECT_FALSE(*empty);

        MovementParameters parameters;
        parameters.collisionPoly = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
        parameters.maxMovementPerStep = 0.0f;
        parameters.maximumCorrection = 8.0f;
        parameters.maximumPlatformCorrection = 1.0f;
        parameters.maximumPlatformCorrectionVelocityFactor = 0.0f;
        parameters.gravityEnabled = true;
        parameters.gravityMultiplier = 1.0f;
        parameters.airBuoyancy = 0.0f;
        parameters.liquidBuoyancy = 0.0f;
        parameters.frictionEnabled = false;
        parameters.stickyCollision = false;
        parameters.bounceFactor = 0.0f;
        parameters.slopeSlidingFactor = 0.0f;
        parameters.ignorePlatformCollision = false;
        parameters.speedLimit = 1000.0f;

        struct Contact {
            Vec2F position;
            Vec2F velocity;
            Vec2F expectedPosition;
            Vec2F expectedVelocity;
            bool ignorePlatforms;
            bool onGround;
        };
        for (auto const& contact :
             std::array{Contact{{4, 2}, {0, -60}, {4, 1.25f}, {0, -46}, false, true},
                        Contact{{7.5f, 2}, {37.5f, -60}, {7.75f, 1.25f}, {15, -46}, false, true},
                        Contact{{2.5f, 5}, {0, -60}, {2.5f, 4.25f}, {0, -46}, false, true},
                        Contact{{2.5f, 5}, {0, -60}, {2.5f, 4}, {0, -61}, true, false}}) {
            parameters.ignorePlatformCollision = contact.ignorePlatforms;
            auto made = MovementController::create(root, parameters);
            ASSERT_TRUE(made) << made.error().what();
            auto controller = *made;
            controller->init(*world);
            auto uninit = make_scope_exit([&] { controller->uninit(); });
            controller->set_position(Vec2F(origin) + contact.position);
            controller->set_velocity(contact.velocity);
            ASSERT_TRUE(controller->tick_master(1.0f / 60.0f));
            auto position = controller->position() - Vec2F(origin);
            EXPECT_NEAR(position[0], contact.expectedPosition[0], 0.0002f);
            EXPECT_NEAR(position[1], contact.expectedPosition[1], 0.0002f);
            EXPECT_NEAR(controller->x_velocity(), contact.expectedVelocity[0], 0.02f);
            EXPECT_NEAR(controller->y_velocity(), contact.expectedVelocity[1], 0.02f);
            EXPECT_EQ(controller->on_ground(), contact.onGround);
            EXPECT_FALSE(controller->is_collision_stuck());
            EXPECT_FALSE(controller->is_null_colliding());
        }

        // Repeat the same sweep after placing terrain inside its broad phase.
        // Identical start, velocity and query bounds do not imply identical contacts.
        {
            auto sweep = parameters;
            sweep.maxMovementPerStep = 0.125f;
            auto made = MovementController::create(root, sweep);
            ASSERT_TRUE(made) << made.error().what();
            auto body = *made;
            body->init(*world);
            auto uninit = make_scope_exit([&] { body->uninit(); });
            for (bool solid : {false, true}) {
                if (solid) {
                    for (int x = 12; x <= 14; ++x)
                        ASSERT_TRUE(place(origin + Vec2I(x, 4), TileCollisionOverride::Block));
                }
                body->set_position(Vec2F(origin) + Vec2F(13.5f, 6));
                body->set_velocity({0, -60});
                ASSERT_TRUE(body->tick_master(1.0f / 60.0f));
                EXPECT_NEAR(body->y_position() - origin[1], solid ? 5.25f : 5.0f, 0.001f);
                EXPECT_EQ(body->on_ground(), solid);
                EXPECT_FALSE(body->is_collision_stuck());
            }
        }

        // At the fifth substep penetration exceeds the half-extent. SAT on
        // either terrain piece alone can choose the joint instead of the face.
        auto projectile = parameters;
        projectile.collisionPoly = PolyF(RectF(-0.125f, -0.125f, 0.125f, 0.125f));
        projectile.maxMovementPerStep = 0.25f;
        projectile.gravityEnabled = false;
        projectile.stopOnFirstBounce = true;
        projectile.bounceFactor = 1.0f;
        projectile.ignorePlatformCollision = false;
        for (auto normal : {Vec2F(-1, 0), Vec2F(0, 1)}) {
            bool wall = normal[0] != 0;
            auto face = Vec2F(origin) + (wall ? Vec2F(8, 4.5f) : Vec2F(4.5f, 1));
            for (float offset : {0.0f, -0.03125f}) {
                auto target = face;
                target[wall ? 1 : 0] += offset;
                auto made = MovementController::create(root, projectile);
                ASSERT_TRUE(made) << made.error().what();
                auto body = *made;
                body->init(*world);
                auto uninit = make_scope_exit([&] { body->uninit(); });
                body->set_position(target + normal * 0.825f);
                body->set_velocity(normal * -30.0f);
                for (int tick = 1; tick <= 8; ++tick) {
                    ASSERT_TRUE(body->tick_master(1.0f / 60.0f));
                    EXPECT_FALSE(body->is_collision_stuck());
                    EXPECT_FALSE(body->is_null_colliding());
                    if (tick < 2)
                        continue;
                    auto expected = target + normal * (0.125f + (tick - 2) * 0.5f);
                    for (unsigned axis = 0; axis < 2; ++axis) {
                        EXPECT_NEAR(body->position()[axis], expected[axis], 0.001f);
                        EXPECT_NEAR(body->velocity()[axis], normal[axis] * 30.0f, 0.001f);
                    }
                }
            }
        }

        // Real high-speed movement must keep its substeps; a benchmark win must not
        // come from skipping collision work and tunnelling through the same floor.
        parameters.ignorePlatformCollision = false;
        parameters.maxMovementPerStep = 0.125f;
        auto made = MovementController::create(root, parameters);
        ASSERT_TRUE(made) << made.error().what();
        auto controller = *made;
        controller->init(*world);
        auto uninit = make_scope_exit([&] { controller->uninit(); });
        controller->set_position(Vec2F(origin) + Vec2F(4, 6));
        controller->set_velocity(Vec2F(0, -600));
        ASSERT_TRUE(controller->tick_master(1.0f / 60.0f));
        EXPECT_GE(controller->y_position(), origin[1] + 1.25f - 0.0002f);
        EXPECT_LE(controller->y_position(), origin[1] + 1.25f + 0.0002f);
        EXPECT_TRUE(controller->on_ground());
        EXPECT_FALSE(controller->is_collision_stuck());
        EXPECT_FALSE(controller->is_null_colliding());

        // A sleeping point has no contacts. Giving it a body must wake it
        // immediately, even with no position or velocity change.
        {
            auto sleeping = parameters;
            sleeping.restDuration = 30;
            sleeping.gravityEnabled = false;
            sleeping.collisionPoly = PolyF{};
            auto madePoint = MovementController::create(root, sleeping);
            ASSERT_TRUE(madePoint);
            auto body = *madePoint;
            body->init(*world);
            auto release = make_scope_exit([&] { body->uninit(); });
            body->set_position(Vec2F(origin) + Vec2F(4, 1.125f));
            ASSERT_TRUE(body->tick_master(1.f / 60));
            body->set_collision_poly(*parameters.collisionPoly);
            ASSERT_TRUE(body->tick_master(1.f / 60));
            EXPECT_NEAR(body->y_position() - origin[1], 1.25f, 0.001f);
        }

        // A scalar patch must restore the configured shape after a live override.
        controller->set_collision_poly(PolyF{});
        MovementParameters scalar;
        scalar.gravityEnabled = false;
        if (!fixture.check(bool(controller->apply_parameters(scalar)),
                           "apply scalar movement patch"))
            return;
        if (!fixture.check(controller->collision_poly() == *parameters.collisionPoly,
                           "restore configured collision shape"))
            return;

        MovementParameters bounce;
        bounce.bounceFactor = 0.5f;
        if (!fixture.check(bool(controller->apply_parameters(bounce)),
                           "configure stationary bounce"))
            return;
        controller->set_position(Vec2F(origin) + Vec2F(4, 1.125f));
        controller->set_velocity({});
        if (!fixture.check(bool(controller->tick_master(1.0f / 60)), "resolve stationary overlap"))
            return;
        if (!fixture.check(controller->y_position() >= origin[1] + 1.25f &&
                               controller->velocity() == Vec2F{},
                           "separate stationary body without inventing bounce velocity"))
            return;

        MovementParameters point;
        point.collisionPoly = PolyF{};
        if (!fixture.check(bool(controller->apply_parameters(point)), "configure point body"))
            return;
        auto tile = origin + Vec2I(4, 5);
        if (!fixture.check(bool(world->set_liquid(tile, LiquidId(1), 0.75f, 1)),
                           "seed liquid at point body"))
            return;
        controller->set_position(Vec2F(tile) + Vec2F(0.25f, 0.25f));
        controller->set_velocity({});
        if (!fixture.check(bool(controller->tick_master(1.0f / 60)),
                           "tick authoritative point body"))
            return;
        if (!fixture.check(controller->liquid_id() == LiquidId(1) &&
                               controller->liquid_percentage() == 0.75f,
                           "master samples point liquid"))
            return;
        if (!fixture.check(bool(controller->tick_slave(1.0f / 60)), "tick replica point body"))
            return;
        if (!fixture.check(controller->liquid_id() == LiquidId(1) &&
                               controller->liquid_percentage() == 0.75f,
                           "replica samples point liquid"))
            return;

        point.maxMovementPerStep = std::numeric_limits<float>::min();
        if (!fixture.check(bool(controller->apply_parameters(point)),
                           "configure tiny positive movement step"))
            return;
        controller->set_velocity({10, 0});
        fixture.check(!controller->tick_master(1.0f / 60),
                      "reject unrepresentable movement substep count");

        // Alternate seam contacts with single-cell contacts. Changing one
        // side of the wall between sweeps invalidates only the affected patch.
        // Detached shots see the same live world without a staged solution.
        auto database = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        auto config = Json::parse(R"({
            "scripts":[], "periodicActions":[], "actionOnCollide":[], "actionOnHit":[],
            "timeToLive":10, "onlyHitTerrain":true, "acceleration":0, "bounces":-1,
            "movementSettings":{
                "collisionEnabled":true, "gravityEnabled":false, "frictionEnabled":false,
                "stickyCollision":false, "bounceFactor":1, "stopOnFirstBounce":true,
                "maxMovementPerStep":0, "maximumCorrection":0.2,
                "enableSurfaceSlopeCorrection":false,
                "collisionPoly":[[-0.125,-0.125],[0.125,-0.125],[0.125,0.125],[-0.125,0.125]]
            }
        })");
        ASSERT_TRUE(config);
        EntityMap map({2048, 2048}, 1, 2048);
        std::vector<std::shared_ptr<Projectile>> shots;
        auto release = make_scope_exit([&] {
            for (auto const& shot : shots) {
                map.remove_entity(shot->entity_id());
                EXPECT_TRUE(shot->uninit());
            }
        });
        for (unsigned i = 0; i < 1027; ++i) {
            auto shot = (*database)->create_projectile("grenade", *config);
            ASSERT_TRUE(shot);
            (*shot)->set_initial_position(Vec2F(origin) + Vec2F(7.5f, i % 2 ? 7.f : 4.5f));
            (*shot)->set_initial_velocity({15, 0});
            ASSERT_TRUE((*shot)->init(*world, EntityId(i + 1), EntityMode::Master));
            shots.push_back(*shot);
            if (i >= 2)
                ASSERT_TRUE(map.add_entity(*shot));
        }
        ExecutionRuntime runtime("terrain patches", 4);
        std::pmr::vector<EntityHandle> removals;
        constexpr float DT = 1.f / 60;
        EntityMap::MotionUpdate turn{DT, SimulationBatches(runtime), world->geometry(), {},
                                     std::ref(removals)};
        for (unsigned tick = 1; tick <= 2; ++tick) {
            if (tick == 2)
                ASSERT_TRUE(place(origin + Vec2I(7, 4), TileCollisionOverride::Block));
            ASSERT_TRUE(shots[0]->update(DT, tick));
            ASSERT_TRUE(shots[1]->update(DT, tick));
            ASSERT_TRUE(map.update_by_type({}, turn));
            EXPECT_TRUE(removals.empty());
            for (std::size_t i = 2; i < shots.size(); ++i) {
                EXPECT_EQ(shots[i]->position(), shots[i % 2]->position()) << i;
                EXPECT_EQ(shots[i]->velocity(), shots[i % 2]->velocity()) << i;
                EXPECT_EQ(shots[i]->movement_controller().is_collision_stuck(),
                          shots[i % 2]->movement_controller().is_collision_stuck()) << i;
            }
        }
        EXPECT_LT(shots[1]->velocity()[0], 0.f);
        EXPECT_TRUE(runtime.finish());
    });
