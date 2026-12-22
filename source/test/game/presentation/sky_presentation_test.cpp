import std;
import star.algorithm;
import star.asset_path;
import star.assets;
import star.biome;
import star.buffer;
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
import star.directives;
import star.file;
import star.image;
import star.net_compatibility;
import star.parallax;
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
import star.world_layout;
import star.world_parameters;

#include "gtest/gtest.h"

using namespace Star;

namespace {
auto advance_sky(Sky& sky, double dt) {
    sky.begin_update();
    return sky.update(dt);
}
}  // namespace

const GameTestRegistration TWINKLE_FRAMES(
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
            chunk.chunkIndex = {0, 0};
            chunk.systemParameters[system.location()] = std::move(*star);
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
                volatile std::uint64_t infinityBits = 0x7ff0000000000000ull;
                auto infinity = std::bit_cast<double>(static_cast<std::uint64_t>(infinityBits));
                EXPECT_FALSE(
                    CelestialGraphics::draw_system_twinkle(root, **slave, system, infinity));
            }
        }
    });

const GameTestRegistration SKY_DERIVED_PARAMETERS(
    "SkyPresentationTest", "ChangingWorldKindDropsOnlyTerrestrialFields", [](GameTest& fixture) {
        auto earth = std::make_shared<TerrestrialWorldParameters>();
        earth->dayLength = 111;
        earth->spaceLayer.layerMinHeight = 256;
        earth->atmosphereLayer.layerMinHeight = 128;
        SkyParameters original;
        original.seed = 912;
        original.settings = JsonObject{{"tag", 123}};
        original.horizonImages.emplace_back("west", "east");
        original.read_visitable_parameters(earth);
        if (!fixture.check(original.dayLength == 111 && original.spaceLevel == 256 &&
                               original.surfaceLevel == 128,
                           "terrestrial sky has an explicit day and both atmosphere levels"))
            return;
        auto asteroids = std::make_shared<AsteroidsWorldParameters>();
        asteroids->ambientLightLevel = Color::rgba(20, 40, 60, 255);
        auto dungeon = std::make_shared<FloatingDungeonWorldParameters>();
        dungeon->ambientLightLevel = Color::rgba(80, 100, 120, 255);
        auto checkBarren = [&](std::shared_ptr<VisitableWorldParameters const> const& world,
                               Color expectedLight) {
            SkyParameters derived(original, world);
            auto light = derived.skyColoring.maybe_right_ref();
            fixture.check(!derived.dayLength && !derived.spaceLevel && !derived.surfaceLevel &&
                              derived.skyType == SkyType::Barren && !derived.horizonClouds &&
                              light && light->get() == expectedLight,
                          "barren sky uses only the new world's ambient light");
            fixture.check(derived.seed == original.seed && derived.settings == original.settings &&
                              derived.horizonImages == original.horizonImages,
                          "derivation retains independent sky fields");
        };
        checkBarren(asteroids, asteroids->ambientLightLevel);
        checkBarren(dungeon, dungeon->ambientLightLevel);
        checkBarren({}, Color::PALETTE_BLACK);
    });

const GameTestRegistration FLOATING_DUNGEON_PARALLAX(
    "SkyPresentationTest", "FloatingDungeonFadesParallaxWithItsBiomeSky", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto textures = File::relative_to(overlay, "parallax/images/layout-sky-fade/base");
        ASSERT_TRUE(File::create_directories(textures));
        auto writeConfig = [&](String const& path, Json const& config) {
            return config.repr().and_then([&](String const& text) {
                return File::write_file(text, File::relative_to(overlay, path));
            });
        };
        SkyColoring sky;
        sky.mainColor = Color::rgba(255, 0, 255, 255);
        ASSERT_TRUE(writeConfig("layout-sky-fade.biome",
                                JsonObject{{"name", "layout-sky-fade"},
                                           {"parallax", "layout-sky-fade.parallax"},
                                           {"skyOptions", JsonArray{sky.to_json()}}}));
        ASSERT_TRUE(
            writeConfig("layout-sky-invalid.biome",
                        JsonObject{{"name", "layout-sky-invalid"},
                                   {"parallax", "layout-sky-fade.parallax"},
                                   {"skyOptions", JsonArray{JsonObject{{"mainColor", false}}}}}));
        ASSERT_TRUE(
            writeConfig("layout-sky-fade.parallax",
                        JsonObject{{"layers", JsonArray{JsonObject{{"kind", "layout-sky-fade"},
                                                                   {"parallax", 1},
                                                                   {"noRandomOffset", true},
                                                                   {"nohueshift", true},
                                                                   {"fadePercent", 0.5}}}}}));
        Image texture(1, 1, PixelFormat::RGBA32);
        ASSERT_TRUE(texture.set(0, 0, Vec4B{0, 0, 0, 255}));
        Buffer png;
        ASSERT_TRUE(texture.write_png(fixture.root().logger(), png));
        ASSERT_TRUE(File::write_file(png.take_data(), File::relative_to(textures, "1.png")));

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();

        constexpr std::uint64_t SEED = 124;
        FloatingDungeonWorldParameters parameters{};
        parameters.worldSize = {96, 96};
        parameters.dungeonSurfaceHeight = 48;
        parameters.ambientLightLevel = Color::rgba(0, 255, 0, 255);
        parameters.biome = "layout-sky-fade";
        auto layout = WorldLayout::build_floating_dungeon_layout(**root, parameters, SEED);
        ASSERT_TRUE(layout) << layout.error().what();
        auto weighting = layout->get_weighting(16, 48);
        ASSERT_FALSE(weighting.empty());
        auto biome = layout->get_biome(weighting[0].region.get().environmentBiomeIndex);
        ASSERT_TRUE(biome && biome->get()->parallax);
        auto const& layers = biome->get()->parallax->layers();
        ASSERT_EQ(layers.size(), 1u);
        ASSERT_EQ(layers[0].textures.size(), 1u);
        auto image = (*assets)->image(
            AssetPath::add_directives(layers[0].textures[0], layers[0].directives.string()));
        ASSERT_TRUE(image) << image.error().what();
        auto pixel = (*image)->get(0, 0);
        ASSERT_TRUE(pixel) << pixel.error().what();
        // Halfway from black to magenta in linear light, encoded to sRGB.
        EXPECT_EQ(*pixel, Vec4B(188, 0, 188, 255));

        parameters.biome.reset();
        auto barren = WorldLayout::build_floating_dungeon_layout(**root, parameters, SEED);
        ASSERT_TRUE(barren) << barren.error().what();
        auto barrenWeighting = barren->get_weighting(16, 48);
        ASSERT_FALSE(barrenWeighting.empty());
        auto const& region = barrenWeighting[0].region.get();
        EXPECT_EQ(region.blockBiomeIndex, NULL_BIOME_INDEX);
        EXPECT_EQ(region.environmentBiomeIndex, NULL_BIOME_INDEX);

        parameters.biome = "layout-sky-invalid";
        auto invalid = WorldLayout::build_floating_dungeon_layout(**root, parameters, SEED);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>()) << invalid.error().what();
    });

const GameTestRegistration SKY_LOCATION_RETRY(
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
        thread.set_pause(std::make_shared<std::atomic<bool>>(true));
        Uuid const ship(root.random()), dock(root.random());
        SystemLocation const origin(Vec2F{10, 20});
        if (!fixture.check(bool(thread.add_client(1, ship, 10, origin)),
                           "register a ship at its original position"))
            return;
        auto initial = thread.client_sky_parameters(1);
        auto arrival = SystemClientShip::create(**world, ship, dock);
        if (!fixture.check(initial && arrival,
                           "prepare a ship state referring to an unavailable dock"))
            return;
        auto state = (*arrival)->write_net_state(0);
        if (!fixture.check(state && (*world)->client_ship(1)->read_net_state(state->first),
                           "apply the arrived ship location"))
            return;
        auto failed = thread.update();
        auto retained = thread.client_sky_parameters(1);
        if (!fixture.check(!failed && thread.client_ship_location(1) == origin && retained &&
                               retained->seed == initial->seed,
                           "an unresolved dock cannot replace either half of the published "
                           "location and sky"))
            return;
        auto config = (*world)->system_object_config("playerstation", dock);
        if (!fixture.check(bool(config), "load the station configuration"))
            return;
        config->skyParameters.seed = initial->seed ^ 1;
        auto station = SystemObject::create(root, std::move(*config), dock, Vec2F{20, 30});
        if (!fixture.check(station && (*world)->add_object(*station) == true,
                           "install the previously unavailable station"))
            return;
        auto retried = thread.update();
        auto published = thread.client_sky_parameters(1);
        fixture.check(retried && thread.client_ship_location(1) == SystemLocation(dock) &&
                          published && published->seed == (initial->seed ^ 1),
                      "the same arrival now publishes the dock and its own sky");
    });

const GameTestRegistration
    SKY_PRESENTATION_TIME("SkyPresentationTest", "SamplesWithoutAdvancingTheClock",
                          [](GameTest& fixture) {
                              auto sky = Sky::create(fixture.root());
                              ASSERT_TRUE(sky);
                              ASSERT_TRUE(advance_sky(**sky, 0.04));
                              for (float alpha : {0.25f, 0.75f, 0.25f}) {
                                  auto sample = (*sky)->render_data(alpha);

                                  EXPECT_NEAR(sample.epochTime, 0.04 * alpha, 1e-9);
                                  EXPECT_DOUBLE_EQ((*sky)->epoch_time(), 0.04);
                              }
                              ASSERT_TRUE(advance_sky(**sky, 0.04));
                              auto previous = (*sky)->render_data(-1.0f);
                              auto paused = (*sky)->render_data(1.0f);
                              auto beyond = (*sky)->render_data(2.0f);

                              EXPECT_DOUBLE_EQ(previous.epochTime, 0.04);
                              EXPECT_DOUBLE_EQ(paused.epochTime, 0.08);
                              EXPECT_DOUBLE_EQ(beyond.epochTime, 0.08);
                          });

const GameTestRegistration
    SKY_PRESENTATION_WRAP("SkyPresentationTest", "DayAndRotationWrapDoNotSweepBackwards",
                          [](GameTest& fixture) {
                              SkyParameters parameters;
                              parameters.dayLength = 60.0f;
                              auto sky = Sky::create(fixture.root(), parameters, true);
                              ASSERT_TRUE(sky);
                              ASSERT_TRUE(advance_sky(**sky, 59.99));
                              ASSERT_TRUE(advance_sky(**sky, 0.02));
                              auto middle = (*sky)->render_data(0.5f);

                              EXPECT_NEAR(middle.epochTime, 60.0, 1e-9);
                              EXPECT_NEAR(std::remainder(middle.timeOfDay, 60.0f), 0.0f, 1e-5f);
                              EXPECT_NEAR(std::sin(middle.orbitAngle), 0.0f, 1e-5f);
                              EXPECT_NEAR(std::cos(middle.orbitAngle), 1.0f, 1e-5f);
                              EXPECT_NEAR(std::sin(middle.starRotation), 0.0f, 1e-5f);
                              EXPECT_NEAR(std::cos(middle.starRotation), 1.0f, 1e-5f);
                          });

const GameTestRegistration SKY_PRESENTATION_DAWN(
    "SkyPresentationTest", "DawnAndAtmosphereShareTheOrbitSampleWithoutChangingLogic",
    [](GameTest& fixture) {
        SkyParameters parameters;
        parameters.skyType = SkyType::Atmospheric;
        parameters.dayLength = 128;
        parameters.surfaceLevel = 10;
        parameters.spaceLevel = 110;
        parameters.settings = JsonObject{{"dayTransitionTime", 8}, {"skyLevelExponent", 2}};
        SkyColoring colors;
        colors.morningColors = {Color::rgb(255, 0, 0), Color::rgb(0, 255, 0)};
        colors.morningLightColor = Color::rgb(0, 0, 255);
        colors.dayLightColor = Color::PALETTE_WHITE;
        parameters.skyColoring.set_left(colors);
        auto sky = Sky::create(fixture.root(), parameters, false);
        ASSERT_TRUE(sky);
        (*sky)->set_epoch_time(126);
        (*sky)->set_altitude(10);
        ASSERT_TRUE(advance_sky(**sky, 0));
        (*sky)->set_altitude(110);
        ASSERT_TRUE(advance_sky(**sky, 4));
        for (float alpha : {0.5f, 0.0f, 1.0f, 0.5f}) {
            auto sample = (*sky)->render_data(alpha);
            EXPECT_NEAR(sample.dayLevel, alpha, 1e-5f);
            EXPECT_FLOAT_EQ(sample.skyAlpha, (1 - alpha) * (1 - alpha));
            if (alpha == 0.5f) {
                EXPECT_EQ(sample.topRectColor.to_rgba(), Vec4B(255, 0, 0, 63));
                EXPECT_EQ(sample.bottomRectColor.to_rgba(), Vec4B(0, 255, 0, 63));
                EXPECT_EQ(sample.environmentLight.to_rgb(), Vec3B(0, 0, 255));
            }
            EXPECT_FLOAT_EQ((*sky)->day_level(), 1.0f);
            EXPECT_FLOAT_EQ((*sky)->sky_alpha(), 0.0f);
            EXPECT_EQ((*sky)->environment_light(), Color::PALETTE_WHITE);
        }
        (*sky)->reset_presentation();
        auto snapped = (*sky)->render_data(0);
        EXPECT_FLOAT_EQ(snapped.skyAlpha, 0.0f);
        EXPECT_FLOAT_EQ(snapped.dayLevel, 1.0f);
        EXPECT_FLOAT_EQ(snapped.presentationAlpha, 1.0f);
    });

const GameTestRegistration SKY_PRESENTATION_CLOUDS(
    "SkyPresentationTest", "FractionalCloudOrbitDoesNotRestartAtTheDayBoundary",
    [](GameTest& fixture) {
        for (float speed : {0.5f, -0.5f}) {
            SkyParameters parameters;
            parameters.dayLength = 64;
            parameters.settings = JsonObject{
                {"planetHorizon", JsonObject{{"cloudCount", JsonArray{1, 1}},
                                              {"cloudSpeed", JsonArray{speed, speed}},
                                              {"cloudRadius", JsonArray{40, 40}},
                                              {"clouds", JsonArray{"cloud"}},
                                              {"yCenter", 0}}}};
            auto sky = Sky::create(fixture.root(), parameters, true);
            ASSERT_TRUE(sky);
            auto initial = (*sky)->render_data(1).front_orbiters({200, 100});
            ASSERT_TRUE(initial);
            ASSERT_EQ(initial->size(), 1u);
            (*sky)->set_epoch_time(63.99);
            ASSERT_TRUE(advance_sky(**sky, 0.02));
            // After a day the cloud must be opposite its starting position,
            // including samples immediately either side of the wrap.
            auto opposite = Vec2F(200, 0) - initial->front().position;
            for (float alpha : {0.0f, 0.5f, 1.0f, 0.5f}) {
                auto clouds = (*sky)->render_data(alpha).front_orbiters({200, 100});
                ASSERT_TRUE(clouds);
                ASSERT_EQ(clouds->size(), 1u);
                EXPECT_NEAR(clouds->front().position[0], opposite[0], 0.021f);
                EXPECT_NEAR(clouds->front().position[1], opposite[1], 0.021f);
            }
        }
    });

const GameTestRegistration SKY_NONPOSITIVE_DAY_LENGTH(
    "SkyPresentationTest", "NonpositiveNetworkDayLengthUsesUnsetSkyClock", [](GameTest& fixture) {
        auto client = Sky::create(fixture.root());
        ASSERT_TRUE(client);
        auto const defaultLength = (*client)->day_length();

        for (int length : {0, -1}) {
            // Send the mod's value directly, without preparing it on an Asterbound server.
            Json parameters = JsonObject{{"seed", 42}, {"dayLength", length}};
            auto payload = DataStreamBuffer::serialize(parameters);
            ASSERT_TRUE(payload);
            DataStreamBuffer delta;
            ASSERT_TRUE(delta.write(false));
            ASSERT_TRUE(delta.write_vlq_u(1));
            ASSERT_TRUE(delta.write(*payload));
            ASSERT_TRUE(delta.write_vlq_u(0));
            ASSERT_TRUE((*client)->read_update(delta.take_data()));

            EXPECT_EQ((*client)->seed(), 42u);
            (*client)->set_epoch_time(defaultLength + 1.0);
            ASSERT_TRUE(advance_sky(**client, 1.0));
            EXPECT_EQ((*client)->day(), 0u);
            EXPECT_FLOAT_EQ((*client)->time_of_day(), 0.0f);
            auto sample = (*client)->render_data(0.5f);
            EXPECT_FLOAT_EQ(sample.dayLength, defaultLength);
            EXPECT_FLOAT_EQ(sample.timeOfDay, 0.0f);
            EXPECT_FLOAT_EQ(sample.orbitAngle, 0.0f);
        }
    });

const GameTestRegistration SKY_PRESENTATION_FLIGHT(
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

        EXPECT_NEAR(middle.starOffset[0], 0.2f, 1e-5f);
        EXPECT_NEAR(current.starOffset[0], 0.4f, 1e-5f);

        SkyParameters destination;
        destination.seed = 1234;
        destination.settings = JsonObject{{"flashTimer", 1.0f}, {"hyperspaceSlowdownTime", 2.0f}};
        ASSERT_TRUE((*sky)->stop_flying_at(destination));
        ASSERT_TRUE(advance_sky(**sky, 0.04));
        auto reset = (*sky)->render_data(0.0f);
        current = (*sky)->render_data(1.0f);

        EXPECT_EQ(reset.type, SkyType::Orbital);
        ASSERT_TRUE(reset.definition);
        EXPECT_EQ(reset.definition->parameters.seed, destination.seed);
        EXPECT_DOUBLE_EQ(reset.epochTime, current.epochTime);
        EXPECT_EQ(reset.starOffset, current.starOffset);
        EXPECT_FLOAT_EQ(reset.starRotation, current.starRotation);
        EXPECT_EQ(reset.worldOffset, current.worldOffset);
        EXPECT_FLOAT_EQ(reset.flashColor.alpha_f(), 1.0f);
        ASSERT_TRUE(advance_sky(**sky, 0.125));
        EXPECT_FLOAT_EQ((*sky)->render_data(0.5f).flashColor.alpha_f(), 0.9375f);
        EXPECT_FLOAT_EQ((*sky)->sky_flash_color().alpha_f(), 0.875f);
    });

const GameTestRegistration
    SKY_PRESENTATION_RESET("SkyPresentationTest", "ClockCorrectionsAndExplicitResetsDiscardHistory",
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

                               EXPECT_DOUBLE_EQ(corrected.epochTime, 4.0);

                               ASSERT_TRUE(advance_sky(**client, 0.04));
                               auto sample = (*client)->render_data(0.25f);

                               EXPECT_NEAR(sample.epochTime, 4.01, 1e-9);
                               (*client)->reset_presentation();
                               sample = (*client)->render_data(0.0f);

                               EXPECT_DOUBLE_EQ(sample.epochTime, 4.04);

                               (*client)->set_epoch_time(100.0);
                               sample = (*client)->render_data(0.0f);

                               EXPECT_DOUBLE_EQ(sample.epochTime, 100.0);
                           });

const GameTestRegistration SKY_FAILED_PREPARATION(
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
        for (auto bits : {0x7f800000u, 0xff800000u, 0x7fc00000u}) {
            invalid.dayLength = std::bit_cast<float>(bits);
            fixture.check(!((*sky)->jump_to(invalid)), "reject non-finite day length");
        }
        invalid.dayLength.reset();
        invalid.surfaceLevel = invalid.spaceLevel = 10.0f;
        fixture.check(!((*sky)->jump_to(invalid)), "reject sky.jump_to(invalid)");

        fixture.check(!((*sky)->start_flying(true, false,
                                             JsonObject{
                                                 {"disembarkPath",
                                                  JsonArray{JsonObject{{"time", 1},
                                                                       {"offset", JsonArray{1, 0}},
                                                                       {"rotation", 0}},
                                                            JsonObject{{"time", -1},
                                                                       {"offset", JsonArray{2, 0}},
                                                                       {"rotation", 0}}}}})),
                      "reject sky.start_flying(true, false");
        fixture.check((*sky)->flying_type() == FlyingType::None,
                      "flying_type() matches FlyingType::None");
        fixture.check((*sky)->warp_phase() == WarpPhase::Maintain,
                      "warp_phase() matches WarpPhase::Maintain");
        volatile std::uint64_t infinityBits = 0x7ff0000000000000ull;
        fixture.check(!((*sky)->update(
                          std::bit_cast<double>(static_cast<std::uint64_t>(infinityBits)))),
                      "reject sky.update");

        auto after = (*sky)->render_data(0.25f);

        fixture.check(after.definition == before.definition,
                      "after.definition matches before.definition");
        fixture.check((*sky)->seed() == parameters.seed, "seed() matches parameters.seed");
        fixture.check(after.epochTime == before.epochTime,
                      "after.epoch_time matches before.epoch_time");
        fixture.check((*sky)->epoch_time() == 0.5, "epoch_time() matches 0.5");
        fixture.check(after.starRotation == before.starRotation,
                      "after.star_rotation matches before.star_rotation");
        auto unchanged = (*sky)->write_update(published->second);
        if (!fixture.check(bool(unchanged), "unchanged"))
            return;
        fixture.check(bool(unchanged->first.empty()), "unchanged->first.empty()");
        fixture.check(unchanged->second == published->second,
                      "unchanged->second matches published->second");

        auto noStars = parameters;
        noStars.settings = JsonObject{{"stars", JsonObject{{"frames", 0}}},
                                      {"dayTransitionTime", 0},
                                      {"flashTimer", 0}};
        if (!fixture.check(bool((*sky)->jump_to(std::move(noStars))),
                           "sky.jump_to(move(no_stars))"))
            return;
        auto snapshot = (*sky)->render_data(1.0f);

        if (!fixture.check(bool(snapshot.definition), "snapshot.definition"))
            return;
        fixture.check(snapshot.definition->starFrames == 0u,
                      "snapshot.definition->star_frames matches 0u");
    });

const GameTestRegistration CACHED_DISEMBARK_PATHS(
    "SkyPresentationTest", "SelectedPathPreservesKeyframesAndBackwardClock", [](GameTest& fixture) {
        for (auto type : {SkyType::Barren, SkyType::Space}) {
            bool const space = type == SkyType::Space;
            SkyParameters parameters;
            parameters.skyType = type;
            auto sky = Sky::create(fixture.root(), parameters, true);
            if (!fixture.check(bool(sky), "sky"))
                return;
            auto clock = std::make_shared<Clock>(false);
            clock->set_time(10);
            (*sky)->set_reference_clock(clock);
            fixture.check((*sky)->epoch_time() == 10, "epoch_time() matches 10");

            auto const origin = space ? String("spaceDisembarkOrigin") : String("disembarkOrigin");
            auto const path = space ? String("spaceDisembarkPath") : String("disembarkPath");
            auto const unusedPath = space ? String("disembarkPath") : String("spaceDisembarkPath");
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
                                                               {unusedPath, false}})),
                            "sky.start_flying(false, false,"))
                return;

            auto checkPose = [&](float x, float y, float degrees) {
                auto sample = (*sky)->render_data(1.0f);

                fixture.check(sample.type == SkyType::Orbital,
                              "sample.type matches SkyType::Orbital");
                fixture.check(sample.worldOffset == Vec2F(x, y),
                              "sample.world_offset matches Vec2F(x, y)");
                fixture
                    .check(std::abs(sample.worldRotation -
                                    degrees * constants::DEGREES_TO_RADIANS) <= 1e-6,
                           "sample.world_rotation matches degrees * Constants::degrees_to_radians");
            };
            (*sky)->state_update();
            if (!fixture.check(bool((*sky)->update(0.5)), "sky.update(0.5)"))
                return;
            checkPose(15, -1, 22.5);
            clock->adjust_time(0.5);
            if (!fixture.check(bool((*sky)->update(99)), "sky.update(99)"))
                return;
            checkPose(20, 0, 30);
            clock->adjust_time(1);
            if (!fixture.check(bool((*sky)->update(99)), "sky.update(99)"))
                return;
            fixture.check((*sky)->flying_type() == FlyingType::Disembarking,
                          "flying_type() matches FlyingType::Disembarking");
            checkPose(40, 4, 60);
            clock->adjust_time(-0.75);
            if (!fixture.check(bool((*sky)->update(99)), "sky.update(99)"))
                return;
            checkPose(25, 1, 37.5);
            clock->adjust_time(1);
            if (!fixture.check(bool((*sky)->update(99)), "sky.update(99)"))
                return;
            fixture.check((*sky)->flying_type() == FlyingType::Warp,
                          "flying_type() matches FlyingType::Warp");
            fixture.check((*sky)->warp_phase() == WarpPhase::SpeedingUp,
                          "warp_phase() matches WarpPhase::SpeedingUp");
            checkPose(25, 1, 37.5);
        }
    });

const GameTestRegistration INSTANT_ARRIVAL_PATH(
    "SkyPresentationTest", "NetworkArrivalAcceptsInstantKeyframes", [](GameTest& fixture) {
        auto server = Sky::create(fixture.root());
        auto client = Sky::create(fixture.root());
        ASSERT_TRUE(server);
        ASSERT_TRUE(client);
        ASSERT_TRUE((*server)->start_flying(true, true, JsonObject{{"flyingTimer", 0}}));
        (*server)->state_update();

        auto frame = [](int time, int x) {
            return JsonObject{{"time", time}, {"offset", JsonArray{x, 0}}, {"rotation", x}};
        };
        SkyParameters destination;
        destination.settings =
            JsonObject{{"flyMaxVelocity", 0},
                       {"hyperspaceSlowdownTime", 1},
                       {"arrivalOrigin", frame(0, 5)},
                       {"arrivalPath", JsonArray{frame(0, 10), frame(1, 20), frame(0, 30),
                                                 frame(0, 40), frame(1, 60)}}};
        ASSERT_TRUE((*server)->stop_flying_at(destination));
        ASSERT_TRUE((*server)->update(0.25));
        auto update = (*server)->write_update();
        ASSERT_TRUE(update);
        ASSERT_TRUE((*client)->read_update(update->first));
        ASSERT_EQ((*client)->warp_phase(), WarpPhase::SlowingDown);
        ASSERT_TRUE((*client)->update(1));
        ASSERT_EQ((*client)->flying_type(), FlyingType::Arriving);

        auto checkPose = [&](double dt, float x) {
            ASSERT_TRUE((*client)->update(dt));
            auto const sample = (*client)->render_data(1.0f);
            EXPECT_EQ(sample.worldOffset, Vec2F(x, 0));
            EXPECT_NEAR(sample.worldRotation, x * constants::DEGREES_TO_RADIANS, 1e-6);
        };
        checkPose(-0.25, 5);
        checkPose(0.25, 10);
        checkPose(0.5, 15);
        checkPose(0.5, 20);
        checkPose(0.5, 50);
        checkPose(0.5, 60);
        ASSERT_TRUE((*client)->update(0.125));
        EXPECT_FALSE((*client)->flying());
    });

const GameTestRegistration INSTANT_DISEMBARK_PATH(
    "SkyPresentationTest", "InstantDisembarkAppliesLastPoseAndEntersWarp", [](GameTest& fixture) {
        auto sky = Sky::create(fixture.root());
        ASSERT_TRUE(sky);
        JsonArray path{JsonObject{{"time", 0}, {"offset", JsonArray{1, 2}}, {"rotation", 0}},
                       JsonObject{{"time", 0}, {"offset", JsonArray{3, 4}}, {"rotation", 45}}};
        ASSERT_TRUE((*sky)->start_flying(false, false, JsonObject{{"disembarkPath", path}}));
        (*sky)->state_update();
        ASSERT_TRUE((*sky)->update(0.125));
        EXPECT_EQ((*sky)->flying_type(), FlyingType::Warp);
        auto const sample = (*sky)->render_data(1.0f);
        EXPECT_EQ(sample.worldOffset, Vec2F(3, 4));
        EXPECT_NEAR(sample.worldRotation, 45 * constants::DEGREES_TO_RADIANS, 1e-6);
    });

const GameTestRegistration CACHED_ARRIVAL_PATH(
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
        destination.skyType = SkyType::Space;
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

        auto checkPose = [&](Vec2F const& position) {
            auto sample = (*sky)->render_data(0.0f);

            fixture.check(sample.worldOffset == position, "sample.world_offset matches position");
        };
        if (!fixture.check(bool(advance_sky(**sky, 0.25)), "advance_sky(**sky, 0.25)"))
            return;
        fixture.check((*sky)->warp_phase() == WarpPhase::SlowingDown,
                      "warp_phase() matches WarpPhase::SlowingDown");
        fixture.check((*sky)->type() == SkyType::Orbital, "type() matches SkyType::Orbital");
        fixture.check((*sky)->seed() == destination.seed, "seed() matches destination.seed");
        checkPose({100, 12});

        if (!fixture.check(bool((*sky)->update(1)), "sky.update(1)"))
            return;
        fixture.check((*sky)->flying_type() == FlyingType::Arriving,
                      "flying_type() matches FlyingType::Arriving");
        if (!fixture.check(bool((*sky)->update(0.5)), "sky.update(0.5)"))
            return;
        checkPose({105, 15});
        if (!fixture.check(bool((*sky)->update(0.5)), "sky.update(0.5)"))
            return;
        fixture.check((*sky)->flying_type() == FlyingType::Arriving,
                      "flying_type() matches FlyingType::Arriving");
        checkPose({110, 18});
        if (!fixture.check(bool((*sky)->update(0.125)), "sky.update(0.125)"))
            return;
        fixture.check(!((*sky)->flying()), "reject sky.flying()");
        checkPose({110, 18});
    });

const GameTestRegistration SKY_BAD_NETWORK_DELTA(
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
            fixture.check(current.epochTime == before.epochTime,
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
        fixture.check(corrected.epochTime == 4, "corrected.epoch_time matches 4");
        fixture.check((*client)->seed() == parameters.seed, "seed() matches parameters.seed");
        fixture.check((*client)->type() == SkyType::Orbital, "type() matches SkyType::Orbital");
        fixture.check((*client)->flying_type() == FlyingType::None,
                      "flying_type() matches FlyingType::None");
        fixture.check((*client)->warp_phase() == WarpPhase::Maintain,
                      "warp_phase() matches WarpPhase::Maintain");
    });

const GameTestRegistration SKY_LEGACY_WIRE(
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

const GameTestRegistration SKY_PARAMETER_WIRE(
    "SkyParametersTest", "StandaloneWireMatchesLegacyPairBodies", [](GameTest& fixture) {
        using LegacySkyBody = std::pair<List<std::pair<String, float>>, Vec2F>;
        std::optional<LegacySkyBody> const legacyPlanet =
            LegacySkyBody{{{"planet", 1.25f}, {"clouds", 0.75f}}, Vec2F(0.5f, 0.25f)};
        List<LegacySkyBody> const legacyMoons = {LegacySkyBody{{{"first", 2.0f}, {"glow", 0.5f}},
                                                               Vec2F(-0.25f, 0.75f)},
                                                 LegacySkyBody{{{"second", 0.25f}},
                                                               Vec2F(0.125f, -0.5f)}};
        SkyParameters parameters;
        parameters.seed = 635;
        parameters.dayLength = 123;
        parameters.nearbyPlanet = SkyBody{legacyPlanet->first, legacyPlanet->second};
        for (auto const& [layers, position] : legacyMoons)
            parameters.nearbyMoons.push_back({layers, position});
        parameters.horizonImages.emplace_back("west", "east");
        parameters.horizonClouds = false;
        parameters.skyType = SkyType::Atmospheric;
        parameters.spaceLevel = 1200;
        parameters.surfaceLevel = 700;
        parameters.sunType = "sun";
        parameters.settings = JsonObject{{"tag", 35}};

        for (unsigned version : {2u, 3u}) {
            DataStreamBuffer legacy;
            legacy.set_stream_compatibility_version(version);
            auto fields = legacy << parameters.seed << parameters.dayLength << legacyPlanet
                                 << legacyMoons << parameters.horizonImages
                                 << parameters.horizonClouds << parameters.skyType
                                 << parameters.skyColoring << parameters.spaceLevel
                                 << parameters.surfaceLevel << parameters.sunType;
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
            if (!fixture.check(decoded.nearbyPlanet.has_value(), "decoded planet is present"))
                return;
            fixture.check(decoded.nearbyPlanet->layers == legacyPlanet->first,
                          "decoded planet layers match in order");
            fixture.check(decoded.nearbyPlanet->position == legacyPlanet->second,
                          "decoded planet position matches");
            if (!fixture.check(decoded.nearbyMoons.size() == legacyMoons.size(),
                               "decoded moon count matches"))
                return;
            for (std::size_t i = 0; i < legacyMoons.size(); ++i) {
                fixture.check(decoded.nearbyMoons[i].layers == legacyMoons[i].first,
                              "decoded moon layers match in order");
                fixture.check(decoded.nearbyMoons[i].position == legacyMoons[i].second,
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

const GameTestRegistration SKY_PARAMETER_JSON(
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
            fixture.check(!sky->nearbyPlanet, "null or omitted planet is absent");
            fixture.check(sky->nearbyMoons.empty(), "null or omitted satellites are empty");
            fixture.check(sky->horizonImages.empty(), "null or omitted horizon images are empty");
        }

        std::uint64_t const skySeed = 101;
        std::uint64_t const moonSeed = 37;
        JsonArray const planetLayers = {JsonObject{{"image", "planet"}, {"scale", 1.25}},
                                        JsonObject{{"image", "clouds"}, {"scale", 0.75}}};
        JsonArray const horizons = {JsonObject{{"left", "west"}, {"right", "east"}}};
        Json const coloring = SkyColoring{}.to_json();
        auto sky = SkyParameters::create(
            JsonObject{{"seed", skySeed},
                       {"planet", JsonObject{{"pos", JsonArray{0.25, 0.75}},
                                             {"seed", false},
                                             {"layers", planetLayers}}},
                       {"satellites", JsonArray{JsonObject{{"pos", Json{}},
                                                           {"seed", moonSeed},
                                                           {"layers", JsonArray{}}},
                                                JsonObject{{"layers", JsonArray{}}}}},
                       {"horizonImages", horizons},
                       {"skyColoring", coloring},
                       {"ambientLightLevel", false}});
        if (!fixture.check(bool(sky),
                           "explicit position and coloring take precedence over invalid fallbacks"))
            return;
        if (!fixture.check(sky->nearbyPlanet.has_value(), "planet is present"))
            return;
        fixture.check(sky->nearbyPlanet->position == Vec2F(0.25f, 0.75f),
                      "explicit planet position matches");
        fixture.check(sky->nearbyPlanet->layers ==
                          List<std::pair<String, float>>{{"planet", 1.25f}, {"clouds", 0.75f}},
                      "planet layers and scales match in order");
        Vec2F const seededPosition(static_random_float(skySeed, moonSeed, "x"),
                                   static_random_float(skySeed, moonSeed, "y"));
        if (!fixture.check(sky->nearbyMoons.size() == 2u, "both satellites decode"))
            return;
        fixture.check(sky->nearbyMoons[0].position == seededPosition,
                      "null position falls back to seed");
        fixture.check(sky->nearbyMoons[1].position == Vec2F(),
                      "omitted position and seed default to zero");
        fixture.check(sky->horizonImages == List<std::pair<String, String>>{{"west", "east"}},
                      "horizon images match");

        auto encoded = sky->to_json();
        if (!fixture.check(bool(encoded), "encode decoded sky parameters as JSON"))
            return;
        auto planet = encoded->get("planet");
        if (!fixture.check(bool(planet), "encoded planet is present"))
            return;
        fixture.check(*planet == Json(JsonObject{{"layers", planetLayers},
                                                 {"pos", JsonArray{0.25, 0.75}}}),
                      "planet JSON stores ordered layers and explicit position");
        auto moons = encoded->get("satellites");
        if (!fixture.check(bool(moons), "encoded satellites are present"))
            return;
        fixture.check(*moons == Json(JsonArray{JsonObject{{"layers", JsonArray{}},
                                                          {"pos", JsonArray{seededPosition[0],
                                                                            seededPosition[1]}}},
                                               JsonObject{{"layers", JsonArray{}},
                                                          {"pos", JsonArray{0, 0}}}}),
                      "satellite JSON stores resolved positions in order");
        auto encodedColoring = encoded->get("skyColoring");
        if (!fixture.check(bool(encodedColoring), "encoded coloring is present"))
            return;
        fixture.check(*encodedColoring == coloring, "preferred sky coloring is preserved");

        for (auto const& key : StringList{"planet", "satellites", "horizonImages"})
            fixture.check(!SkyParameters::create(JsonObject{{"seed", skySeed}, {key, false}}),
                          "reject a non-null malformed optional field");
        fixture.check(!SkyParameters::create(
                          JsonObject{{"seed", skySeed}, {"satellites", JsonArray{Json{}}}}),
                      "reject a null satellite within the array");
        fixture.check(!SkyParameters::create(
                          JsonObject{{"seed", skySeed}, {"horizonImages", JsonArray{false}}}),
                      "reject a malformed horizon entry");
        fixture.check(!SkyParameters::create(
                          JsonObject{{"seed", skySeed}, {"planet", JsonObject{}}}),
                      "reject a planet without layers");
        for (Json const& badLayers : {Json{}, Json(false), Json(JsonArray{false})})
            fixture.check(!SkyParameters::create(
                              JsonObject{{"seed", skySeed},
                                         {"planet", JsonObject{{"layers", badLayers}}}}),
                          "reject null or malformed layers");
        fixture.check(!SkyParameters::create(
                          JsonObject{{"seed", skySeed},
                                     {"planet", JsonObject{{"pos", JsonArray{0}},
                                                           {"seed", moonSeed},
                                                           {"layers", JsonArray{}}}}}),
                      "reject malformed explicit position instead of falling back to a valid seed");
    });
