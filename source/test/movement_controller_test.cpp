#include "gtest/gtest.h"

import std;
import star.format;
import star.game_test;
import star.root;
import star.file;
import star.algorithm;
import star.movement_controller;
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
import star.actor_movement_controller;
import star.data_stream_devices;
import star.byte_array;

using namespace Star;

TEST(ActorMovementWire, LegacyParametersAndNestedJumpProfiles) {
    // Presence bytes and big-endian payloads, independent of the current writer.
    constexpr char LEGACY[] =
        "\x01\x3f\x80\x00\x00"               // mass = 1
        "\0\0\0\0\0\0\0\0\0\0"               // gravityMultiplier through speedLimit
        "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"   // standingPoly through liquidForce
        "\0\0\0\0\0\x01\x00\0\0\0"           // air: multiJump = false
        "\0\0\0\0\0\0\0\0\x01\x01"           // liquid: collisionCancelled = true
        "\0\0\0\0\0"                         // fallStatusSpeedMin through physicsEffectCategories
        "\x01\x00\0\0\x01\x40\x00\x00\x00";  // collisionEnabled = false, pathExploreRate = 2
    ByteArray bytes({LEGACY, sizeof(LEGACY) - 1});
    DataStreamBuffer input(bytes);
    ActorMovementParameters p;
    p.groundMovementMinimumSustain = 3.0f;
    p.groundMovementMaximumSustain = 4.0f;
    p.groundMovementCheckDistance = 5.0f;
    ASSERT_TRUE(input >> p);
    EXPECT_EQ(p.mass, 1.0f);
    EXPECT_EQ(p.airJumpProfile.multiJump, false);
    EXPECT_EQ(p.liquidJumpProfile.collisionCancelled, true);
    EXPECT_EQ(p.collisionEnabled, false);
    EXPECT_EQ(p.pathExploreRate, 2.0f);
    EXPECT_EQ(p.groundMovementMinimumSustain, 3.0f);
    EXPECT_EQ(p.groundMovementMaximumSustain, 4.0f);
    EXPECT_EQ(p.groundMovementCheckDistance, 5.0f);
    DataStreamBuffer output;
    ASSERT_TRUE(output << p);
    EXPECT_EQ(output.data(), bytes);
}

TEST(ActorMovementWire, ModifierFlagOrderAndTruncatedPrefix) {
    constexpr char LEGACY[] =
        "\x3f\x80\0\0\x40\0\0\0\x40\x40\0\0\x40\x80\0\0\x40\xa0\0\0\x01\x00\x01\x00";
    ByteArray bytes({LEGACY, sizeof(LEGACY) - 1});
    DataStreamBuffer input(bytes);
    ActorMovementModifiers m;
    ASSERT_TRUE(input >> m);
    EXPECT_EQ(m.groundMovementModifier, 1.0f);
    EXPECT_EQ(m.liquidMovementModifier, 2.0f);
    EXPECT_EQ(m.speedModifier, 3.0f);
    EXPECT_EQ(m.airJumpModifier, 4.0f);
    EXPECT_EQ(m.liquidJumpModifier, 5.0f);
    EXPECT_TRUE(m.runningSuppressed);
    EXPECT_FALSE(m.jumpingSuppressed);
    EXPECT_TRUE(m.facingSuppressed);
    EXPECT_FALSE(m.movementSuppressed);
    DataStreamBuffer output;
    ASSERT_TRUE(output << m);
    EXPECT_EQ(output.data(), bytes);

    DataStreamBuffer truncated(ByteArray({LEGACY, 8}));
    m.liquidMovementModifier = m.liquidJumpModifier = -1.0f;
    EXPECT_FALSE(truncated >> m);
    EXPECT_EQ(m.liquidMovementModifier, 2.0f);
    EXPECT_EQ(m.liquidJumpModifier, -1.0f);
}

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
    });
