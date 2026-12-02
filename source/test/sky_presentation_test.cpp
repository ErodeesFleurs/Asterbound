import std;
import star.byte_array;
import star.celestial_coordinate;
import star.celestial_database;
import star.celestial_graphics;
import star.celestial_parameters;
import star.celestial_types;
import star.either;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.list;
import star.net_compatibility;
import star.sky;
import star.sky_parameters;
import star.sky_types;
import star.sky_render_data;
import star.game_test;
import star.root;
import star.json;
import star.string;
import star.time;
import star.vector;
import star.math_common;
import star.color;
import star.static_random;
import star.system_world;
import star.system_world_server;
import star.system_world_server_thread;
import star.uuid;
import star.world_parameters;

#include "gtest/gtest.h"

using namespace Star;

namespace {
auto advance_sky(Sky& sky, double dt) {
    sky.begin_update();
    return sky.update(dt);
}
}  // namespace

const GameTestRegistration twinkle_frames(
    "CelestialGraphics", "TwinkleWrapsAtPeriodAndRejectsInvalidPhase", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto master = CelestialMasterDatabase::create(root);
        ASSERT_TRUE(master);
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto slave =
            CelestialSlaveDatabase::create(*assets, root.random(), (*master)->base_information());
        ASSERT_TRUE(slave);
        CelestialCoordinate const system(Vec3I(0, 0, 1));
        for (int period : {2, 0}) {
            Json params = JsonObject{{"twinkleTime", JsonArray{period, period}},
                                     {"twinkleFrames", "frames"},
                                     {"twinkleBackground", "background"}};
            auto star = CelestialParameters::create(root, system, 5, "Star", std::move(params));
            ASSERT_TRUE(star);
            CelestialChunk chunk;
            chunk.chunk_index = {0, 0};
            chunk.system_parameters[system.location()] = std::move(*star);
            List<CelestialResponse> responses;
            responses.push_back(make_left(std::move(chunk)));
            ASSERT_TRUE((*slave)->push_responses(std::move(responses)));
            auto layers = CelestialGraphics::draw_system_twinkle(root, **slave, system, 2.0);
            if (period == 0) {
                EXPECT_FALSE(layers);
            } else {
                ASSERT_TRUE(layers);
                ASSERT_EQ(layers->size(), 2u);
                EXPECT_EQ((*layers)[0].first, "background");
                EXPECT_EQ((*layers)[1].first, "frames:0");
                volatile std::uint64_t infinity_bits = 0x7ff0000000000000ull;
                auto infinity = std::bit_cast<double>(static_cast<std::uint64_t>(infinity_bits));
                EXPECT_FALSE(
                    CelestialGraphics::draw_system_twinkle(root, **slave, system, infinity));
            }
        }
    });

const GameTestRegistration sky_derived_parameters(
    "SkyPresentationTest", "ChangingWorldKindDropsOnlyTerrestrialFields", [](GameTest& fixture) {
        auto earth = std::make_shared<TerrestrialWorldParameters>();
        earth->dayLength = 111;
        earth->spaceLayer.layerMinHeight = 256;
        earth->atmosphereLayer.layerMinHeight = 128;
        SkyParameters original;
        original.seed = 912;
        original.settings = JsonObject{{"tag", 123}};
        original.horizon_images.emplace_back("west", "east");
        original.read_visitable_parameters(earth);
        if (!fixture.check(original.day_length == 111 && original.space_level == 256 &&
                               original.surface_level == 128,
                           "terrestrial sky has an explicit day and both atmosphere levels"))
            return;
        auto asteroids = std::make_shared<AsteroidsWorldParameters>();
        asteroids->ambientLightLevel = Color::rgba(20, 40, 60, 255);
        auto dungeon = std::make_shared<FloatingDungeonWorldParameters>();
        dungeon->ambient_light_level = Color::rgba(80, 100, 120, 255);
        auto check_barren = [&](std::shared_ptr<VisitableWorldParameters const> const& world,
                                Color expected_light) {
            SkyParameters derived(original, world);
            auto light = derived.sky_coloring.maybe_right_ref();
            fixture.check(!derived.day_length && !derived.space_level && !derived.surface_level &&
                              derived.sky_type == SkyType::Barren && !derived.horizon_clouds &&
                              light && light->get() == expected_light,
                          "barren sky uses only the new world's ambient light");
            fixture.check(derived.seed == original.seed && derived.settings == original.settings &&
                              derived.horizon_images == original.horizon_images,
                          "derivation retains independent sky fields");
        };
        check_barren(asteroids, asteroids->ambientLightLevel);
        check_barren(dungeon, dungeon->ambient_light_level);
        check_barren({}, Color::PALETTE_BLACK);
    });

const GameTestRegistration sky_location_retry(
    "SkyPresentationTest", "FailedDockSkyRetainsLocationUntilTheSameDockCanBeResolved",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto master = CelestialMasterDatabase::create(root);
        auto assets = root.assets();
        if (!fixture.check(master && assets, "load the system database and assets"))
            return;
        auto database =
            CelestialSlaveDatabase::create(*assets, root.random(), (*master)->base_information());
        if (!fixture.check(bool(database), "create the client celestial catalogue"))
            return;
        Vec3I system{41, -23, 7};
        Json store = JsonObject{{"location", JsonArray{41, -23, 7}},
                                {"objects", JsonArray{}},
                                {"lastSpawn", 0},
                                {"objectSpawnTime", 1e10}};
        auto world = SystemWorldServer::create(root, store, std::make_shared<Clock>(), *database);
        if (!fixture.check(bool(world), "load an empty system with no scheduled spawns"))
            return;
        SystemWorldServerThread thread(system, *world, {});
        thread.setPause(std::make_shared<std::atomic<bool>>(true));
        Uuid const ship(root.random()), dock(root.random());
        SystemLocation const origin(Vec2F{10, 20});
        if (!fixture.check(bool(thread.addClient(1, ship, 10, origin)),
                           "register a ship at its original position"))
            return;
        auto initial = thread.clientSkyParameters(1);
        auto arrival = SystemClientShip::create(**world, ship, dock);
        if (!fixture.check(initial && arrival,
                           "prepare a ship state referring to an unavailable dock"))
            return;
        auto state = (*arrival)->write_net_state(0);
        if (!fixture.check(state && (*world)->clientShip(1)->read_net_state(state->first),
                           "apply the arrived ship location"))
            return;
        auto failed = thread.update();
        auto retained = thread.clientSkyParameters(1);
        if (!fixture.check(!failed && thread.clientShipLocation(1) == origin && retained &&
                               retained->seed == initial->seed,
                           "an unresolved dock cannot replace either half of the published "
                           "location and sky"))
            return;
        auto config = (*world)->systemObjectConfig("playerstation", dock);
        if (!fixture.check(bool(config), "load the station configuration"))
            return;
        config->skyParameters.seed = initial->seed ^ 1;
        auto station = SystemObject::create(root, std::move(*config), dock, Vec2F{20, 30});
        if (!fixture.check(station && (*world)->addObject(*station) == true,
                           "install the previously unavailable station"))
            return;
        auto retried = thread.update();
        auto published = thread.clientSkyParameters(1);
        fixture.check(retried && thread.clientShipLocation(1) == SystemLocation(dock) &&
                          published && published->seed == (initial->seed ^ 1),
                      "the same arrival now publishes the dock and its own sky");
    });

const GameTestRegistration
    sky_presentation_time("SkyPresentationTest", "SamplesWithoutAdvancingTheClock",
                          [](GameTest& fixture) {
                              auto sky = Sky::create(fixture.root());
                              ASSERT_TRUE(sky);
                              ASSERT_TRUE(advance_sky(**sky, 0.04));
                              for (float alpha : {0.25f, 0.75f, 0.25f}) {
                                  auto sample = (*sky)->render_data(alpha);

                                  EXPECT_NEAR(sample.epoch_time, 0.04 * alpha, 1e-9);
                                  EXPECT_DOUBLE_EQ((*sky)->epoch_time(), 0.04);
                              }
                              ASSERT_TRUE(advance_sky(**sky, 0.04));
                              auto previous = (*sky)->render_data(-1.0f);
                              auto paused = (*sky)->render_data(1.0f);
                              auto beyond = (*sky)->render_data(2.0f);

                              EXPECT_DOUBLE_EQ(previous.epoch_time, 0.04);
                              EXPECT_DOUBLE_EQ(paused.epoch_time, 0.08);
                              EXPECT_DOUBLE_EQ(beyond.epoch_time, 0.08);
                          });

const GameTestRegistration
    sky_presentation_wrap("SkyPresentationTest", "DayAndRotationWrapDoNotSweepBackwards",
                          [](GameTest& fixture) {
                              SkyParameters parameters;
                              parameters.day_length = 60.0f;
                              auto sky = Sky::create(fixture.root(), parameters, true);
                              ASSERT_TRUE(sky);
                              ASSERT_TRUE(advance_sky(**sky, 59.99));
                              ASSERT_TRUE(advance_sky(**sky, 0.02));
                              auto middle = (*sky)->render_data(0.5f);

                              EXPECT_NEAR(middle.epoch_time, 60.0, 1e-9);
                              EXPECT_NEAR(std::remainder(middle.time_of_day, 60.0f), 0.0f, 1e-5f);
                              EXPECT_NEAR(std::sin(middle.orbit_angle), 0.0f, 1e-5f);
                              EXPECT_NEAR(std::cos(middle.orbit_angle), 1.0f, 1e-5f);
                              EXPECT_NEAR(std::sin(middle.star_rotation), 0.0f, 1e-5f);
                              EXPECT_NEAR(std::cos(middle.star_rotation), 1.0f, 1e-5f);
                          });

const GameTestRegistration sky_presentation_flight(
    "SkyPresentationTest", "FlightMotionSamplesButTransitionsReset", [](GameTest& fixture) {
        auto sky = Sky::create(fixture.root());
        ASSERT_TRUE(sky);
        ASSERT_TRUE((*sky)->start_flying(true, true,
                                         JsonObject{{"flyMaxVelocity", 1000.0f},
                                                    {"starVelocityFactor", 0.01f},
                                                    {"flyingTimer", 0.0f}}));
        (*sky)->state_update();
        ASSERT_TRUE(advance_sky(**sky, 0.04));
        auto middle = (*sky)->render_data(0.5f);
        auto current = (*sky)->render_data(1.0f);

        EXPECT_NEAR(middle.star_offset[0], 0.2f, 1e-5f);
        EXPECT_NEAR(current.star_offset[0], 0.4f, 1e-5f);

        SkyParameters destination;
        destination.seed = 1234;
        ASSERT_TRUE((*sky)->stop_flying_at(destination));
        ASSERT_TRUE(advance_sky(**sky, 0.04));
        auto reset = (*sky)->render_data(0.0f);
        current = (*sky)->render_data(1.0f);

        EXPECT_EQ(reset.type, SkyType::Orbital);
        ASSERT_TRUE(reset.definition);
        EXPECT_EQ(reset.definition->parameters.seed, destination.seed);
        EXPECT_DOUBLE_EQ(reset.epoch_time, current.epoch_time);
        EXPECT_EQ(reset.star_offset, current.star_offset);
        EXPECT_FLOAT_EQ(reset.star_rotation, current.star_rotation);
        EXPECT_EQ(reset.world_offset, current.world_offset);
    });

const GameTestRegistration
    sky_presentation_reset("SkyPresentationTest", "ClockCorrectionsAndExplicitResetsDiscardHistory",
                           [](GameTest& fixture) {
                               auto server = Sky::create(fixture.root());
                               auto client = Sky::create(fixture.root());
                               ASSERT_TRUE(server);
                               ASSERT_TRUE(client);
                               ASSERT_TRUE((*server)->update(2.0));
                               auto initial = (*server)->write_update();
                               ASSERT_TRUE(initial);
                               ASSERT_TRUE((*client)->read_update(initial->first));
                               ASSERT_TRUE(advance_sky(**client, 0.04));
                               ASSERT_TRUE((*server)->update(2.0));
                               auto delta = (*server)->write_update(initial->second);
                               ASSERT_TRUE(delta);
                               ASSERT_TRUE((*client)->read_update(delta->first));
                               auto corrected = (*client)->render_data(0.0f);

                               EXPECT_DOUBLE_EQ(corrected.epoch_time, 4.0);

                               ASSERT_TRUE(advance_sky(**client, 0.04));
                               auto sample = (*client)->render_data(0.25f);

                               EXPECT_NEAR(sample.epoch_time, 4.01, 1e-9);
                               (*client)->reset_presentation();
                               sample = (*client)->render_data(0.0f);

                               EXPECT_DOUBLE_EQ(sample.epoch_time, 4.04);

                               (*client)->set_epoch_time(100.0);
                               sample = (*client)->render_data(0.0f);

                               EXPECT_DOUBLE_EQ(sample.epoch_time, 100.0);
                           });

const GameTestRegistration sky_failed_preparation(
    "SkyPresentationTest", "FailedPreparationKeepsDefinitionAndMotion", [](GameTest& fixture) {
        SkyParameters parameters;
        parameters.seed = 17;
        auto sky = Sky::create(fixture.root(), parameters, true);
        if (!fixture.check(bool(sky), "sky"))
            return;
        if (!fixture.check(bool(advance_sky(**sky, 0.5)), "advance_sky(**sky, 0.5)"))
            return;
        auto before = (*sky)->render_data(0.25f);

        auto published = (*sky)->write_update();
        if (!fixture.check(bool(published), "published"))
            return;

        auto invalid = parameters;
        invalid.seed = 27;
        invalid.settings = JsonObject{{"speedupTime", 0}};
        fixture.check(!(Sky::create(fixture.root(), invalid, true)),
                      "reject Sky::create(fixture.root(), invalid, true)");
        fixture.check(!((*sky)->jump_to(invalid)), "reject sky.jump_to(invalid)");
        invalid.settings = JsonObject{{"stars", JsonObject{{"frames", -1}}}};
        fixture.check(!((*sky)->jump_to(invalid)), "reject sky.jump_to(invalid)");
        invalid.settings = JsonObject{{"stars", JsonObject{{"frames", 1.5}}}};
        fixture.check(!((*sky)->jump_to(invalid)), "reject sky.jump_to(invalid)");
        invalid.settings =
            JsonObject{{"stars", JsonObject{{"frames", std::numeric_limits<std::int64_t>::max()},
                                            {"list", JsonArray{"a", "b", "c"}}}}};
        fixture.check(!((*sky)->jump_to(invalid)), "reject sky.jump_to(invalid)");
        invalid.settings = JsonObject{};
        invalid.day_length = 0;
        fixture.check(!((*sky)->jump_to(invalid)), "reject sky.jump_to(invalid)");
        invalid.day_length.reset();
        invalid.surface_level = invalid.space_level = 10.0f;
        fixture.check(!((*sky)->jump_to(invalid)), "reject sky.jump_to(invalid)");

        fixture.check(!((*sky)->start_flying(true, false,
                                             JsonObject{
                                                 {"disembarkPath",
                                                  JsonArray{JsonObject{{"time", 1},
                                                                       {"offset", JsonArray{1, 0}},
                                                                       {"rotation", 0}},
                                                            JsonObject{{"time", 0},
                                                                       {"offset", JsonArray{2, 0}},
                                                                       {"rotation", 0}}}}})),
                      "reject sky.start_flying(true, false");
        fixture.check((*sky)->flying_type() == FlyingType::None,
                      "flying_type() matches FlyingType::None");
        fixture.check((*sky)->warp_phase() == WarpPhase::Maintain,
                      "warp_phase() matches WarpPhase::Maintain");
        volatile std::uint64_t infinity_bits = 0x7ff0000000000000ull;
        fixture.check(!((*sky)->update(
                          std::bit_cast<double>(static_cast<std::uint64_t>(infinity_bits)))),
                      "reject sky.update");

        auto after = (*sky)->render_data(0.25f);

        fixture.check(after.definition == before.definition,
                      "after.definition matches before.definition");
        fixture.check((*sky)->seed() == parameters.seed, "seed() matches parameters.seed");
        fixture.check(after.epoch_time == before.epoch_time,
                      "after.epoch_time matches before.epoch_time");
        fixture.check((*sky)->epoch_time() == 0.5, "epoch_time() matches 0.5");
        fixture.check(after.star_rotation == before.star_rotation,
                      "after.star_rotation matches before.star_rotation");
        auto unchanged = (*sky)->write_update(published->second);
        if (!fixture.check(bool(unchanged), "unchanged"))
            return;
        fixture.check(bool(unchanged->first.empty()), "unchanged->first.empty()");
        fixture.check(unchanged->second == published->second,
                      "unchanged->second matches published->second");

        auto no_stars = parameters;
        no_stars.settings = JsonObject{{"stars", JsonObject{{"frames", 0}}},
                                       {"dayTransitionTime", 0},
                                       {"flashTimer", 0}};
        if (!fixture.check(bool((*sky)->jump_to(std::move(no_stars))),
                           "sky.jump_to(move(no_stars))"))
            return;
        auto snapshot = (*sky)->render_data(1.0f);

        if (!fixture.check(bool(snapshot.definition), "snapshot.definition"))
            return;
        fixture.check(snapshot.definition->star_frames == 0u,
                      "snapshot.definition->star_frames matches 0u");
    });

const GameTestRegistration cached_disembark_paths(
    "SkyPresentationTest", "SelectedPathPreservesKeyframesAndBackwardClock", [](GameTest& fixture) {
        for (auto type : {SkyType::Barren, SkyType::Space}) {
            bool const space = type == SkyType::Space;
            SkyParameters parameters;
            parameters.sky_type = type;
            auto sky = Sky::create(fixture.root(), parameters, true);
            if (!fixture.check(bool(sky), "sky"))
                return;
            auto clock = std::make_shared<Clock>(false);
            clock->set_time(10);
            (*sky)->set_reference_clock(clock);
            fixture.check((*sky)->epoch_time() == 10, "epoch_time() matches 10");

            auto const origin = space ? String("spaceDisembarkOrigin") : String("disembarkOrigin");
            auto const path = space ? String("spaceDisembarkPath") : String("disembarkPath");
            auto const unused_path = space ? String("disembarkPath") : String("spaceDisembarkPath");
            if (!fixture
                     .check(bool((*sky)
                                     ->start_flying(false, false,
                                                    JsonObject{{origin,
                                                                JsonObject{{"offset",
                                                                            JsonArray{10, -2}},
                                                                           {"rotation", 15}}},
                                                               {path,
                                                                JsonArray{JsonObject{{"time", 1},
                                                                                     {"offset",
                                                                                      JsonArray{20,
                                                                                                0}},
                                                                                     {"rotation",
                                                                                      30}},
                                                                          JsonObject{{"time", 1},
                                                                                     {"offset",
                                                                                      JsonArray{40,
                                                                                                4}},
                                                                                     {"rotation",
                                                                                      60}}}},
                                                               {unused_path, false}})),
                            "sky.start_flying(false, false,"))
                return;

            auto check_pose = [&](float x, float y, float degrees) {
                auto sample = (*sky)->render_data(1.0f);

                fixture.check(sample.type == SkyType::Orbital,
                              "sample.type matches SkyType::Orbital");
                fixture.check(sample.world_offset == Vec2F(x, y),
                              "sample.world_offset matches Vec2F(x, y)");
                fixture
                    .check(std::abs(sample.world_rotation -
                                    degrees * constants::DEGREES_TO_RADIANS) <= 1e-6,
                           "sample.world_rotation matches degrees * Constants::degrees_to_radians");
            };
            (*sky)->state_update();
            if (!fixture.check(bool((*sky)->update(0.5)), "sky.update(0.5)"))
                return;
            check_pose(15, -1, 22.5);
            clock->adjust_time(0.5);
            if (!fixture.check(bool((*sky)->update(99)), "sky.update(99)"))
                return;
            check_pose(20, 0, 30);
            clock->adjust_time(1);
            if (!fixture.check(bool((*sky)->update(99)), "sky.update(99)"))
                return;
            fixture.check((*sky)->flying_type() == FlyingType::Disembarking,
                          "flying_type() matches FlyingType::Disembarking");
            check_pose(40, 4, 60);
            clock->adjust_time(-0.75);
            if (!fixture.check(bool((*sky)->update(99)), "sky.update(99)"))
                return;
            check_pose(25, 1, 37.5);
            clock->adjust_time(1);
            if (!fixture.check(bool((*sky)->update(99)), "sky.update(99)"))
                return;
            fixture.check((*sky)->flying_type() == FlyingType::Warp,
                          "flying_type() matches FlyingType::Warp");
            fixture.check((*sky)->warp_phase() == WarpPhase::SpeedingUp,
                          "warp_phase() matches WarpPhase::SpeedingUp");
            check_pose(25, 1, 37.5);
        }
    });

const GameTestRegistration cached_arrival_path(
    "SkyPresentationTest", "RejectedDestinationRetainsPreparedArrival", [](GameTest& fixture) {
        auto sky = Sky::create(fixture.root());
        if (!fixture.check(bool(sky), "sky"))
            return;
        if (!fixture.check(bool((*sky)->start_flying(true, true,
                                                     JsonObject{{"flyingTimer", 0},
                                                                {"flyMaxVelocity", 0}})),
                           "sky.start_flying(true, true"))
            return;
        (*sky)->state_update();
        SkyParameters destination;
        destination.seed = 53;
        destination.sky_type = SkyType::Space;
        destination.settings =
            JsonObject{{"flyMaxVelocity", 0},
                       {"hyperspaceSlowdownTime", 1},
                       {"arrivalPath", false},
                       {"spaceArrivalOrigin",
                        JsonObject{{"offset", JsonArray{100, 12}}, {"rotation", 0}}},
                       {"spaceArrivalPath", JsonArray{JsonObject{{"time", 1},
                                                                 {"offset", JsonArray{110, 18}},
                                                                 {"rotation", 0}}}}};
        if (!fixture.check(bool((*sky)->stop_flying_at(destination)),
                           "sky.stop_flying_at(destination)"))
            return;
        auto rejected = destination;
        rejected.seed = 54;
        rejected.settings = JsonObject{{"spaceArrivalOrigin", JsonObject{{"rotation", false}}}};
        fixture.check(!((*sky)->stop_flying_at(std::move(rejected))),
                      "reject sky.stop_flying_at(move(rejected))");
        fixture.check(!((*sky)->update(std::numeric_limits<double>::max())),
                      "reject sky.update(std::numeric_limits<double>::max())");
        fixture.check((*sky)->epoch_time() == 0, "epoch_time() matches 0");
        fixture.check((*sky)->seed() == 0u, "seed() matches 0u");
        fixture.check((*sky)->warp_phase() == WarpPhase::Maintain,
                      "warp_phase() matches WarpPhase::Maintain");

        auto check_pose = [&](Vec2F const& position) {
            auto sample = (*sky)->render_data(0.0f);

            fixture.check(sample.world_offset == position, "sample.world_offset matches position");
        };
        if (!fixture.check(bool(advance_sky(**sky, 0.25)), "advance_sky(**sky, 0.25)"))
            return;
        fixture.check((*sky)->warp_phase() == WarpPhase::SlowingDown,
                      "warp_phase() matches WarpPhase::SlowingDown");
        fixture.check((*sky)->type() == SkyType::Orbital, "type() matches SkyType::Orbital");
        fixture.check((*sky)->seed() == destination.seed, "seed() matches destination.seed");
        check_pose({100, 12});

        if (!fixture.check(bool((*sky)->update(1)), "sky.update(1)"))
            return;
        fixture.check((*sky)->flying_type() == FlyingType::Arriving,
                      "flying_type() matches FlyingType::Arriving");
        if (!fixture.check(bool((*sky)->update(0.5)), "sky.update(0.5)"))
            return;
        check_pose({105, 15});
        if (!fixture.check(bool((*sky)->update(0.5)), "sky.update(0.5)"))
            return;
        fixture.check((*sky)->flying_type() == FlyingType::Arriving,
                      "flying_type() matches FlyingType::Arriving");
        check_pose({110, 18});
        if (!fixture.check(bool((*sky)->update(0.125)), "sky.update(0.125)"))
            return;
        fixture.check(!((*sky)->flying()), "reject sky.flying()");
        check_pose({110, 18});
    });

const GameTestRegistration sky_bad_network_delta(
    "SkyPresentationTest", "RejectedDeltaCannotPoisonSparseRetry", [](GameTest& fixture) {
        SkyParameters parameters;
        parameters.seed = 7;
        auto server = Sky::create(fixture.root(), parameters, true);
        auto client = Sky::create(fixture.root());
        if (!fixture.check(bool(server), "server"))
            return;
        if (!fixture.check(bool(client), "client"))
            return;
        if (!fixture.check(bool((*server)->update(2)), "server.update(2)"))
            return;
        auto full = (*server)->write_update();
        if (!fixture.check(bool(full), "full"))
            return;
        if (!fixture.check(bool((*client)->read_update(full->first)),
                           "client.read_update(full->first)"))
            return;
        if (!fixture.check(bool(advance_sky(**client, 0.5)), "advance_sky(**client, 0.5)"))
            return;
        auto before = (*client)->render_data(0.25f);

        // The group can decode and mutate earlier fields before failing on a
        // later one. Also exercise failure after all outer fields have decoded.
        enum class Failure { InvalidJson, InvalidSettings, Truncated };
        for (auto failure : {Failure::InvalidJson, Failure::InvalidSettings, Failure::Truncated}) {
            auto rejected = parameters;
            rejected.seed = 8;
            if (failure == Failure::InvalidSettings)
                rejected.settings = JsonObject{{"hyperspaceSlowdownTime", 0}};
            auto json = rejected.to_json();
            if (!fixture.check(bool(json), "json"))
                return;
            auto payload = DataStreamBuffer::serialize(*json);
            if (!fixture.check(bool(payload), "payload"))
                return;
            if (failure == Failure::InvalidJson)
                payload->clear();
            DataStreamBuffer delta;
            if (!fixture.check(bool(delta.write(false)), "delta.write(false)"))
                return;
            if (!fixture.check(bool(delta.write_vlq_u(1)), "delta.write_vlq_u(1)"))
                return;
            if (!fixture.check(bool(delta.write(*payload)), "delta.write(*payload)"))
                return;
            if (!fixture.check(bool(delta.write_vlq_u(2)), "delta.write_vlq_u(2)"))
                return;
            if (!fixture.check(bool(delta.viwrite(std::to_underlying(SkyType::Space))),
                               "delta.viwrite(std::to_underlying(SkyType::Space))"))
                return;
            if (!fixture.check(bool(delta.write_vlq_u(3)), "delta.write_vlq_u(3)"))
                return;
            if (!fixture.check(bool(delta.write(99.0)), "delta.write(99.0)"))
                return;
            if (!fixture.check(bool(delta.write_vlq_u(4)), "delta.write_vlq_u(4)"))
                return;
            if (!fixture.check(bool(delta.vuwrite(std::to_underlying(FlyingType::Warp))),
                               "delta.vuwrite(std::to_underlying(FlyingType::Warp))"))
                return;
            if (!fixture.check(bool(delta.write_vlq_u(9)), "delta.write_vlq_u(9)"))
                return;
            if (failure != Failure::Truncated) {
                if (!fixture.check(bool(delta.viwrite(std::to_underlying(WarpPhase::SlowingDown))),
                                   "delta.viwrite(std::to_underlying(WarpPhase::SlowingDown))"))
                    return;
                if (!fixture.check(bool(delta.write_vlq_u(0)), "delta.write_vlq_u(0)"))
                    return;
            }
            fixture.check(!((*client)->read_update(delta.take_data())),
                          "reject client.read_update(delta.take_data())");
            auto current = (*client)->render_data(0.25f);

            fixture.check(current.definition == before.definition,
                          "current.definition matches before.definition");
            fixture.check(current.epoch_time == before.epoch_time,
                          "current.epoch_time matches before.epoch_time");
            fixture.check((*client)->epoch_time() == 2.5, "epoch_time() matches 2.5");
            fixture.check((*client)->type() == SkyType::Orbital, "type() matches SkyType::Orbital");
            fixture.check((*client)->flying_type() == FlyingType::None,
                          "flying_type() matches FlyingType::None");
        }

        if (!fixture.check(bool((*server)->update(2)), "server.update(2)"))
            return;
        auto sparse = (*server)->write_update(full->second);
        if (!fixture.check(bool(sparse), "sparse"))
            return;
        if (!fixture.check(bool((*client)->read_update(sparse->first)),
                           "client.read_update(sparse->first)"))
            return;
        auto corrected = (*client)->render_data(0.0f);

        fixture.check(corrected.definition == before.definition,
                      "corrected.definition matches before.definition");
        fixture.check(corrected.epoch_time == 4, "corrected.epoch_time matches 4");
        fixture.check((*client)->seed() == parameters.seed, "seed() matches parameters.seed");
        fixture.check((*client)->type() == SkyType::Orbital, "type() matches SkyType::Orbital");
        fixture.check((*client)->flying_type() == FlyingType::None,
                      "flying_type() matches FlyingType::None");
        fixture.check((*client)->warp_phase() == WarpPhase::Maintain,
                      "warp_phase() matches WarpPhase::Maintain");
    });

const GameTestRegistration sky_legacy_wire(
    "SkyPresentationTest", "LegacyWireOrderAndEmbeddedSettingsStayCompatible",
    [](GameTest& fixture) {
        SkyParameters parameters;
        parameters.seed = 635;
        parameters.settings = JsonObject{{"flyMaxVelocity", 8},
                                         {"starVelocityFactor", 0.25},
                                         {"hyperspaceSpeedupTime", 2}};
        auto server = Sky::create(fixture.root(), parameters, true);
        auto client = Sky::create(fixture.root());
        if (!fixture.check(bool(server), "server"))
            return;
        if (!fixture.check(bool(client), "client"))
            return;
        if (!fixture.check(bool((*server)->start_flying(true, true)),
                           "server.start_flying(true, true)"))
            return;
        (*server)->state_update();
        if (!fixture.check(bool((*server)->update(0.5)), "server.update(0.5)"))
            return;

        NetCompatibilityRules const legacy(LEGACY_VERSION);
        auto json = parameters.to_json();
        if (!fixture.check(bool(json), "json"))
            return;
        auto payload = DataStreamBuffer::serialize(*json);
        if (!fixture.check(bool(payload), "payload"))
            return;
        DataStreamBuffer wire;
        wire.set_stream_compatibility_version(legacy);
        if (!fixture.check(bool(wire.write(true)), "wire.write(true)"))
            return;
        if (!fixture.check(bool(wire.write(*payload)), "wire.write(*payload)"))
            return;
        if (!fixture.check(bool(wire.viwrite(std::to_underlying(SkyType::Orbital))),
                           "wire.viwrite(std::to_underlying(SkyType::Orbital))"))
            return;
        if (!fixture.check(bool(wire.write(0.5)), "wire.write(0.5)"))
            return;
        if (!fixture.check(bool(wire.vuwrite(std::to_underlying(FlyingType::Warp))),
                           "wire.vuwrite(std::to_underlying(FlyingType::Warp))"))
            return;
        if (!fixture.check(bool(wire.write(true)), "wire.write(true)"))
            return;
        if (!fixture.check(bool(wire.write(true)), "wire.write(true)"))
            return;
        if (!fixture.check(bool(wire.write(Vec2F(8, 0))), "wire.write(Vec2F(8, 0))"))
            return;
        if (!fixture.check(bool(wire.write(Vec2F(2, 0))), "wire.write(Vec2F(2, 0))"))
            return;
        if (!fixture.check(bool(wire.viwrite(std::to_underlying(WarpPhase::Maintain))),
                           "wire.viwrite(std::to_underlying(WarpPhase::Maintain))"))
            return;
        if (!fixture.check(bool(wire.write(0.5f)), "wire.write(0.5f)"))
            return;
        auto update = (*server)->write_update(0, legacy);
        if (!fixture.check(bool(update), "update"))
            return;
        fixture.check(update->first == wire.take_data(), "update->first matches wire.take_data()");
        if (!fixture.check(bool((*client)->read_update(update->first, legacy)),
                           "client.read_update(update->first, legacy)"))
            return;
        fixture.check((*client)->seed() == parameters.seed, "seed() matches parameters.seed");
        fixture.check((*client)->type() == SkyType::Orbital, "type() matches SkyType::Orbital");
        fixture.check((*client)->warp_phase() == WarpPhase::Maintain,
                      "warp_phase() matches WarpPhase::Maintain");
        auto snapshot = (*client)->render_data(1.0f);

        if (!fixture.check(bool(snapshot.definition), "snapshot.definition"))
            return;
        fixture.check(snapshot.definition->parameters.settings == parameters.settings,
                      "snapshot.definition->parameters.settings matches parameters.settings");
    });

const GameTestRegistration sky_parameter_wire(
    "SkyParametersTest", "StandaloneWireMatchesLegacyPairBodies", [](GameTest& fixture) {
        using LegacySkyBody = std::pair<List<std::pair<String, float>>, Vec2F>;
        std::optional<LegacySkyBody> const legacy_planet =
            LegacySkyBody{{{"planet", 1.25f}, {"clouds", 0.75f}}, Vec2F(0.5f, 0.25f)};
        List<LegacySkyBody> const legacy_moons = {LegacySkyBody{{{"first", 2.0f}, {"glow", 0.5f}},
                                                                Vec2F(-0.25f, 0.75f)},
                                                  LegacySkyBody{{{"second", 0.25f}},
                                                                Vec2F(0.125f, -0.5f)}};
        SkyParameters parameters;
        parameters.seed = 635;
        parameters.day_length = 123;
        parameters.nearby_planet = SkyBody{legacy_planet->first, legacy_planet->second};
        for (auto const& [layers, position] : legacy_moons)
            parameters.nearby_moons.push_back({layers, position});
        parameters.horizon_images.emplace_back("west", "east");
        parameters.horizon_clouds = false;
        parameters.sky_type = SkyType::Atmospheric;
        parameters.space_level = 1200;
        parameters.surface_level = 700;
        parameters.sun_type = "sun";
        parameters.settings = JsonObject{{"tag", 35}};

        for (unsigned version : {2u, 3u}) {
            DataStreamBuffer legacy;
            legacy.set_stream_compatibility_version(version);
            auto fields = legacy << parameters.seed << parameters.day_length << legacy_planet
                                 << legacy_moons << parameters.horizon_images
                                 << parameters.horizon_clouds << parameters.sky_type
                                 << parameters.sky_coloring << parameters.space_level
                                 << parameters.surface_level << parameters.sun_type;
            if (!fixture.check(bool(fields), "write legacy fields and pair bodies"))
                return;
            if (version >= 3 &&
                !fixture.check(bool(legacy << parameters.settings), "write legacy v3 settings"))
                return;

            DataStreamBuffer actual;
            actual.set_stream_compatibility_version(version);
            if (!fixture.check(bool(parameters.write(actual)), "write standalone sky parameters"))
                return;
            fixture.check(actual.data() == legacy.data(),
                          "standalone wire bytes match the legacy pair layout");

            DataStreamReader reader(legacy.span());
            reader.set_stream_compatibility_version(version);
            SkyParameters decoded;
            if (!fixture.check(bool(decoded.read(reader)), "read legacy standalone sky parameters"))
                return;
            fixture.check(decoded.seed == parameters.seed, "decoded seed matches");
            if (!fixture.check(decoded.nearby_planet.has_value(), "decoded planet is present"))
                return;
            fixture.check(decoded.nearby_planet->layers == legacy_planet->first,
                          "decoded planet layers match in order");
            fixture.check(decoded.nearby_planet->position == legacy_planet->second,
                          "decoded planet position matches");
            if (!fixture.check(decoded.nearby_moons.size() == legacy_moons.size(),
                               "decoded moon count matches"))
                return;
            for (std::size_t i = 0; i < legacy_moons.size(); ++i) {
                fixture.check(decoded.nearby_moons[i].layers == legacy_moons[i].first,
                              "decoded moon layers match in order");
                fixture.check(decoded.nearby_moons[i].position == legacy_moons[i].second,
                              "decoded moon position matches");
            }
            fixture.check(decoded.settings ==
                              (version >= 3 ? parameters.settings : Json(JsonObject{})),
                          "only v3 and newer store settings");
            auto done = reader.at_end();
            if (!fixture.check(bool(done), "check the legacy stream boundary"))
                return;
            fixture.check(*done, "legacy record was consumed in full");
        }
    });

const GameTestRegistration sky_parameter_json(
    "SkyParametersTest", "JsonBodiesPreservePositionPriorityAndOptionalArrays",
    [](GameTest& fixture) {
        for (Json const& config : {Json{}, Json(JsonObject{{"seed", 101}}),
                                   Json(JsonObject{{"seed", 101},
                                                   {"planet", Json{}},
                                                   {"satellites", Json{}},
                                                   {"horizonImages", Json{}}})}) {
            auto sky = SkyParameters::create(config);
            if (!fixture.check(bool(sky), "null or omitted optional bodies and arrays decode"))
                return;
            fixture.check(!sky->nearby_planet, "null or omitted planet is absent");
            fixture.check(sky->nearby_moons.empty(), "null or omitted satellites are empty");
            fixture.check(sky->horizon_images.empty(), "null or omitted horizon images are empty");
        }

        std::uint64_t const sky_seed = 101;
        std::uint64_t const moon_seed = 37;
        JsonArray const planet_layers = {JsonObject{{"image", "planet"}, {"scale", 1.25}},
                                         JsonObject{{"image", "clouds"}, {"scale", 0.75}}};
        JsonArray const horizons = {JsonObject{{"left", "west"}, {"right", "east"}}};
        Json const coloring = SkyColoring{}.to_json();
        auto sky = SkyParameters::create(
            JsonObject{{"seed", sky_seed},
                       {"planet", JsonObject{{"pos", JsonArray{0.25, 0.75}},
                                             {"seed", false},
                                             {"layers", planet_layers}}},
                       {"satellites", JsonArray{JsonObject{{"pos", Json{}},
                                                           {"seed", moon_seed},
                                                           {"layers", JsonArray{}}},
                                                JsonObject{{"layers", JsonArray{}}}}},
                       {"horizonImages", horizons},
                       {"skyColoring", coloring},
                       {"ambientLightLevel", false}});
        if (!fixture.check(bool(sky),
                           "explicit position and coloring take precedence over invalid fallbacks"))
            return;
        if (!fixture.check(sky->nearby_planet.has_value(), "planet is present"))
            return;
        fixture.check(sky->nearby_planet->position == Vec2F(0.25f, 0.75f),
                      "explicit planet position matches");
        fixture.check(sky->nearby_planet->layers ==
                          List<std::pair<String, float>>{{"planet", 1.25f}, {"clouds", 0.75f}},
                      "planet layers and scales match in order");
        Vec2F const seeded_position(static_random_float(sky_seed, moon_seed, "x"),
                                    static_random_float(sky_seed, moon_seed, "y"));
        if (!fixture.check(sky->nearby_moons.size() == 2u, "both satellites decode"))
            return;
        fixture.check(sky->nearby_moons[0].position == seeded_position,
                      "null position falls back to seed");
        fixture.check(sky->nearby_moons[1].position == Vec2F(),
                      "omitted position and seed default to zero");
        fixture.check(sky->horizon_images == List<std::pair<String, String>>{{"west", "east"}},
                      "horizon images match");

        auto encoded = sky->to_json();
        if (!fixture.check(bool(encoded), "encode decoded sky parameters as JSON"))
            return;
        auto planet = encoded->get("planet");
        if (!fixture.check(bool(planet), "encoded planet is present"))
            return;
        fixture.check(*planet == Json(JsonObject{{"layers", planet_layers},
                                                 {"pos", JsonArray{0.25, 0.75}}}),
                      "planet JSON stores ordered layers and explicit position");
        auto moons = encoded->get("satellites");
        if (!fixture.check(bool(moons), "encoded satellites are present"))
            return;
        fixture.check(*moons == Json(JsonArray{JsonObject{{"layers", JsonArray{}},
                                                          {"pos", JsonArray{seeded_position[0],
                                                                            seeded_position[1]}}},
                                               JsonObject{{"layers", JsonArray{}},
                                                          {"pos", JsonArray{0, 0}}}}),
                      "satellite JSON stores resolved positions in order");
        auto encoded_coloring = encoded->get("skyColoring");
        if (!fixture.check(bool(encoded_coloring), "encoded coloring is present"))
            return;
        fixture.check(*encoded_coloring == coloring, "preferred sky coloring is preserved");

        for (auto const& key : StringList{"planet", "satellites", "horizonImages"})
            fixture.check(!SkyParameters::create(JsonObject{{"seed", sky_seed}, {key, false}}),
                          "reject a non-null malformed optional field");
        fixture.check(!SkyParameters::create(
                          JsonObject{{"seed", sky_seed}, {"satellites", JsonArray{Json{}}}}),
                      "reject a null satellite within the array");
        fixture.check(!SkyParameters::create(
                          JsonObject{{"seed", sky_seed}, {"horizonImages", JsonArray{false}}}),
                      "reject a malformed horizon entry");
        fixture.check(!SkyParameters::create(
                          JsonObject{{"seed", sky_seed}, {"planet", JsonObject{}}}),
                      "reject a planet without layers");
        for (Json const& bad_layers : {Json{}, Json(false), Json(JsonArray{false})})
            fixture.check(!SkyParameters::create(
                              JsonObject{{"seed", sky_seed},
                                         {"planet", JsonObject{{"layers", bad_layers}}}}),
                          "reject null or malformed layers");
        fixture.check(!SkyParameters::create(
                          JsonObject{{"seed", sky_seed},
                                     {"planet", JsonObject{{"pos", JsonArray{0}},
                                                           {"seed", moon_seed},
                                                           {"layers", JsonArray{}}}}}),
                      "reject malformed explicit position instead of falling back to a valid seed");
    });
