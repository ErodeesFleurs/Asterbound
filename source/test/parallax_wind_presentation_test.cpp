import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.client_context;
import star.directives;
import star.entity_rendering_types;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.input;
import star.input_lua_bindings;
import star.json;
import star.lua;
import star.net_packets;
import star.parallax;
import star.player;
import star.player_factory;
import star.random;
import star.root;
import star.sky;
import star.sky_parameters;
import star.sky_render_data;
import star.string;
import star.universe_client;
import star.uuid;
import star.weather;
import star.weather_types;
import star.world_client;
import star.vector;
import star.world_geometry;
import star.world_render_data;
import star.world_template;

#include "gtest/gtest.h"

using namespace Star;

TEST(ParallaxWindPresentationTest, DirectionMagnitudeAndSignedTimeSampleWithoutIntegrating) {
    ParallaxWindTime wind;
    wind.begin_update(10.0);
    wind.update(10.25, 4.0f);
    for (float alpha : {0.0f, 0.25f, 0.75f, 1.0f, 0.25f}) {
        EXPECT_EQ(wind.sample(alpha), Vec3D(0.25, 1.0, 1.0) * static_cast<double>(alpha));
        EXPECT_EQ(wind.current, Vec3D(0.25, 1.0, 1.0));
        EXPECT_EQ(wind.previous, Vec3D());
        EXPECT_EQ(wind.lastEpoch, 10.25);
    }
    wind.begin_update(10.25);
    wind.update(10.5, -2.0f);
    EXPECT_EQ(wind.sample(0), Vec3D(0.25, 1.0, 1.0));
    EXPECT_EQ(wind.sample(0.5f), Vec3D(0.125, 1.25, 0.75));
    EXPECT_EQ(wind.sample(1), Vec3D(0.0, 1.5, 0.5));
    EXPECT_EQ(wind.sample(-1), wind.previous);
    EXPECT_EQ(wind.sample(2), wind.current);
}

TEST(ParallaxWindPresentationTest, ClockCorrectionResetAndReplacementDoNotMixDomains) {
    ParallaxWindTime wind;
    wind.begin_update(59.75);
    wind.update(60.25, 2.0f);
    // Day boundaries do not wrap the absolute integration clock.
    EXPECT_EQ(wind.sample(0.5f), Vec3D(0.25, 0.5, 0.5));
    wind.reset_presentation();
    EXPECT_EQ(wind.sample(0), wind.sample(1));
    // A corrected clock becomes the next tick's baseline, not elapsed wind time.
    wind.begin_update(10000.0);
    wind.update(10000.25, -4.0f);
    EXPECT_EQ(wind.previous, Vec3D(0.5, 1.0, 1.0));
    EXPECT_EQ(wind.current, Vec3D(0.25, 2.0, 0.0));
    wind.begin_update(10000.25);
    wind.update(1.0, 100.0f);
    EXPECT_EQ(wind.sample(0), wind.sample(1));
    EXPECT_EQ(wind.current, Vec3D(0.25, 2.0, 0.0));
    wind.begin_update(1.0);
    wind.update(1.25, 0.0f);
    // Retain the existing zero-wind direction convention.
    EXPECT_EQ(wind.current, Vec3D(0.0, 2.0, 0.0));
    wind = {};
    for (float alpha : {0.0f, 0.25f, 0.75f, 1.0f})
        EXPECT_EQ(wind.sample(alpha), Vec3D());
}

namespace {

std::vector<String> sample_textures(WorldRenderData const& frame) {
    std::vector<String> textures;
    for (auto const& sample : frame.parallaxLayers.samples())
        textures.push_back(sample.layer.get().textures.front());
    return textures;
}

const GameTestRegistration WEATHER_RETRY_AND_TRANSITION_SNAPSHOTS(
    "ParallaxSnapshotTest", "WeatherRetryAndTransitionSnapshots", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto writeAsset = [&](String const& name, String const& contents) {
            return File::write_file(contents, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(writeAsset("client.config.patch", R"({"parallaxFadeTime":1.0})"));
        ASSERT_TRUE(writeAsset("snapshot.functions",
                               R"({"snapshot-phase":["Linear","Clamp",[0,0],[1,1]]})"));
        ASSERT_TRUE(writeAsset("weather.config.patch",
                               R"({"weatherWarmupTime":4.0,"weatherCooldownTime":4.0})"));
        ASSERT_TRUE(writeAsset(
            "snapshot-a.weather",
            R"({"name":"snapshot-a","duration":[40,40],"maximumWind":4,"parallax":"/snapshot-a.parallax"})"));
        ASSERT_TRUE(writeAsset(
            "snapshot-b.weather",
            R"({"name":"snapshot-b","duration":[40,40],"parallax":"/snapshot-b.parallax"})"));
        ASSERT_TRUE(writeAsset(
            "snapshot-missing.weather",
            R"({"name":"snapshot-missing","duration":[40,40],"parallax":"/snapshot-missing.parallax"})"));
        ASSERT_TRUE(
            writeAsset("snapshot-a.parallax", R"({"layers":[{"kind":"snapshot-a","parallax":1,
      "offset":[10,20],"noRandomOffset":true,"nohueshift":true,"fadePercent":0.25,
      "followsWind":true,"windSpeedMultiplier":2,"minSpeed":[4,3],"maxSpeed":[4,3]}]})"));
        ASSERT_TRUE(writeAsset("snapshot-b.parallax",
                               R"({"layers":[{"kind":"invalid-b","parallax":"invalid",
      "noRandomOffset":true}]})"));
        ASSERT_TRUE(writeAsset("snapshot-current.parallax", R"({"layers":[
      {"kind":"snapshot-current-first","parallax":1,"noRandomOffset":true},
      {"kind":"snapshot-current-high","parallax":2,"noRandomOffset":true,
       "timeOfDayCorrelation":"snapshot-phase"},
      {"kind":"snapshot-current-last","parallax":1,"noRandomOffset":true}]})"));
        ASSERT_TRUE(writeAsset("snapshot-next.parallax", R"({"layers":[
      {"kind":"snapshot-next","parallax":1,"noRandomOffset":true}]})"));

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.mixRandomEntropy = false;
        auto isolated = Root::create(std::move(settings));
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;

        // Pump the real rendering client directly; no background server or GUI is
        // necessary to exercise its WorldStart, weather packets, ticks and snapshots.
        auto input = Input::create(root);
        ASSERT_TRUE(input) << input.error().what();
        auto universe =
            UniverseClient::create(root, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto inputCallbacks = lua_bindings::make_input_callbacks(**input);
        ASSERT_TRUE(inputCallbacks) << inputCallbacks.error().what();
        auto installed = (*universe)->set_lua_callbacks("input", *inputCallbacks);
        ASSERT_TRUE(installed) << installed.error().what();
        auto players = root.content().get<PlayerFactory>();
        ASSERT_TRUE(players) << players.error().what();
        auto player = (*players)->create();
        ASSERT_TRUE(player) << player.error().what();
        ASSERT_TRUE((*player)->finalize_creation());
        auto uuid = (*player)->uuid();
        ASSERT_TRUE(uuid) << uuid.error().what();
        auto context =
            ClientContext::create(root.logger(), Uuid::nil(), *uuid, MIN_CLIENT_CONNECTION_ID, {});
        ASSERT_TRUE(context) << context.error().what();
        (*player)->set_client_context(*context);
        auto client = WorldClient::create(root, *player, (*universe)->lua_root(), **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto& world = **client;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });

        Vec2U const worldSize(128, 128);
        auto worldTemplate = WorldTemplate::create(root, worldSize);
        ASSERT_TRUE(worldTemplate) << worldTemplate.error().what();
        auto templateData = (*worldTemplate)->store();
        ASSERT_TRUE(templateData) << templateData.error().what();
        auto parameters = (*worldTemplate)->sky_parameters();
        parameters.dayLength = 128.0f;
        auto sky = Sky::create(root, parameters, false);
        ASSERT_TRUE(sky) << sky.error().what();
        // One tick spans two double ULPs. A late display sample rounds to
        // the current epoch even though the wind integral is still in flight.
        (*sky)->set_epoch_time(0x1p48 + 34.0);
        auto skyUpdate = (*sky)->write_update();
        ASSERT_TRUE(skyUpdate) << skyUpdate.error().what();
        auto start = std::make_shared<WorldStartPacket>();
        start->clientId = MIN_CLIENT_CONNECTION_ID;
        start->templateData = std::move(*templateData);
        start->skyData = std::move(skyUpdate->first);
        start->playerStart = start->playerRespawn = {64, 64};
        start->respawnInWorld = true;
        start->worldProperties = JsonObject{};
        auto started = world.handle_incoming_packets({start});
        ASSERT_TRUE(started) << started.error().what();
        world.set_client_window({60, 60, 68, 68});
        world.set_full_bright(true);

        auto current = Parallax::create(root, "/snapshot-current.parallax", 17,
                                        (*worldTemplate)->surface_level(), 0.0f);
        ASSERT_TRUE(current) << current.error().what();
        auto next = Parallax::create(root, "/snapshot-next.parallax", 29,
                                     (*worldTemplate)->surface_level(), 0.0f);
        ASSERT_TRUE(next) << next.error().what();
        world.set_parallax(*current);
        WeatherPool pool;
        for (auto const& name :
             std::array<String, 3>{"snapshot-a", "snapshot-b", "snapshot-missing"})
            ASSERT_TRUE(pool.insert(1.0, name));
        auto weather = ServerWeather::create(root);
        ASSERT_TRUE(weather) << weather.error().what();
        (*weather)->setup(std::move(pool), 0, WorldGeometry(worldSize), {});
        auto changeWeather = [&](String const& name,
                                 bool warmup) -> std::expected<void, StarException> {
            if (auto changed = (*weather)->set_weather(name, !warmup); !changed)
                return changed;
            if (warmup) {
                if (auto warmed = (*weather)->update(1.0); !warmed)
                    return warmed;
            }
            auto packet = (*weather)->write_update(0);
            if (!packet)
                return std::unexpected(std::move(packet.error()));
            if (auto received = world.handle_incoming_packets(
                    {std::make_shared<EnvironmentUpdatePacket>(ByteArray{},
                                                               std::move(packet->first))});
                !received)
                return received;
            return world.update(0.125f);
        };
        auto activeA = changeWeather("snapshot-a", true);
        ASSERT_TRUE(activeA) << activeA.error().what();
        ASSERT_FLOAT_EQ((*weather)->weather_intensity(), 0.25f);

        auto texture = [](String const& kind) {
            return "/parallax/images/" + kind + "/base/1.png";
        };
        std::vector<String> expectedA = {texture("snapshot-current-high"),
                                         texture("snapshot-current-first"),
                                         texture("snapshot-current-last"), texture("snapshot-a")};
        WorldRenderData frame;
        auto render = [&](WorldRenderData& output, float alpha = 1.0f) {
            return world.render(output, 0, std::nullopt, PresentationContext(alpha));
        };
        for (float alpha : {0.0f, 0.5f, 1.0f, 0.25f, 0.875f, 0.5f}) {
            auto rendered = render(frame, alpha);
            ASSERT_TRUE(rendered) << rendered.error().what();
            ASSERT_EQ(sample_textures(frame), expectedA);
            EXPECT_FLOAT_EQ(frame.parallaxLayers.samples().front().alpha,
                            frame.skyRenderData.timeOfDay / 128.0f);
            if (alpha == 0.5f)
                EXPECT_FLOAT_EQ(frame.skyRenderData.timeOfDay, 34.0625f);
            auto const& sample = frame.parallaxLayers.samples().back();
            EXPECT_FLOAT_EQ(sample.alpha, 0.25f);
            EXPECT_EQ(sample.speed, Vec2F(0, 3));
            EXPECT_EQ(sample.layer.get().speed, Vec2F(4, 3));
            EXPECT_EQ(sample.layer.get().parallaxOffset, Vec2F(10, 20));
            EXPECT_NEAR(sample.parallaxOffset[0],
                        10.0 -
                            4.0 * (0.125 * (*weather)->wind() * alpha * 2.0) / world.day_length(),
                        1e-6);
            EXPECT_FLOAT_EQ(sample.parallaxOffset[1], 20);
            EXPECT_FALSE(sample.layer.get().directives.empty());
        }

        world.set_parallax(*next);
        auto faded = world.update(0.25f);
        ASSERT_TRUE(faded) << faded.error().what();
        std::vector<String> const expectedTransition = {expectedA[0], expectedA[1], expectedA[2],
                                                        texture("snapshot-next"), expectedA[3]};
        WorldRenderData archivedFrame;
        auto transition = render(archivedFrame);
        ASSERT_TRUE(transition) << transition.error().what();
        ASSERT_EQ(sample_textures(archivedFrame), expectedTransition);
        auto archivedSamples = archivedFrame.parallaxLayers.samples();
        EXPECT_FLOAT_EQ(archivedSamples[2].alpha, 1.0f);
        EXPECT_FLOAT_EQ(archivedSamples[3].alpha, 0.5f);
        EXPECT_FLOAT_EQ(archivedSamples[4].alpha, 0.25f);

        auto activeB = changeWeather("snapshot-b", false);
        ASSERT_TRUE(activeB) << activeB.error().what();
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto broken = render(frame);
            ASSERT_FALSE(broken)
                << "Malformed weather B was incorrectly cached as a successful empty overlay";
            EXPECT_TRUE(broken.error().is<JsonException>()) << broken.error().what();
            EXPECT_TRUE(frame.parallaxLayers.samples().empty());
        }
        ASSERT_TRUE(writeAsset("snapshot-b.parallax", R"({"verticalOrigin":8,"layers":[
      {"kind":"snapshot-b","parallax":1,"noRandomOffset":true}]})"));
        ASSERT_TRUE(writeAsset("snapshot-a.parallax", R"({"layers":[
      {"kind":"unexpected-a-reload","parallax":1,"noRandomOffset":true}]})"));
        ASSERT_TRUE(root.hot_reload());

        // A failed B neither consumes B's key nor discards the previously built A.
        auto backToA = changeWeather("snapshot-a", true);
        ASSERT_TRUE(backToA) << backToA.error().what();
        ASSERT_TRUE(render(frame));
        EXPECT_EQ(sample_textures(frame), expectedTransition);
        auto backToB = changeWeather("snapshot-b", false);
        ASSERT_TRUE(backToB) << backToB.error().what();
        auto retried = render(frame);
        ASSERT_TRUE(retried) << retried.error().what();
        std::vector<String> const expectedB = {expectedA[0], texture("snapshot-b"), expectedA[1],
                                               expectedA[2], texture("snapshot-next")};
        ASSERT_EQ(sample_textures(frame), expectedB);
        auto const retriedSamples = frame.parallaxLayers.samples();
        EXPECT_FLOAT_EQ(retriedSamples[1].alpha, 1.0f);
        EXPECT_FLOAT_EQ(retriedSamples[2].alpha, 0.75f);
        EXPECT_FLOAT_EQ(retriedSamples[4].alpha, 1.0f);

        auto missing = changeWeather("snapshot-missing", false);
        ASSERT_TRUE(missing) << missing.error().what();
        auto absent = render(frame);
        ASSERT_TRUE(absent) << absent.error().what();
        std::vector<String> const expectedMissing = {expectedA[0], expectedA[1], expectedA[2],
                                                     texture("snapshot-next")};
        EXPECT_EQ(sample_textures(frame), expectedMissing);

        // A previously published frame keeps its sources even after the world drops
        // them, including the weather overlay no longer present in the active cache.
        current->reset();
        next->reset();
        frame.parallaxLayers.clear();
        ASSERT_FALSE(frame.tiles.empty());
        ASSERT_TRUE(
            world.handle_incoming_packets({std::make_shared<WorldStopPacket>("fixture exit")}));
        ASSERT_TRUE(render(frame));
        EXPECT_TRUE(frame.tiles.empty());
        EXPECT_TRUE(frame.parallaxLayers.samples().empty());
        EXPECT_EQ(sample_textures(archivedFrame), expectedTransition);
    });

}  // namespace
