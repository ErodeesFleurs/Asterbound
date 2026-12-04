import std;
import star.algorithm;
import star.buffer;
import star.byte_array;
import star.data_stream_devices;
import star.file;
import star.format;
import star.image;
import star.json;
import star.random;
import star.weighted_pool;
import star.color;
import star.bi_map;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.string;
import star.thread;
import star.directives;
import star.asset_path;
import star.assets;
import star.animation;
import star.drawable;
import star.particle;
import star.weather_types;
import star.world_geometry;
import star.vector;
import star.tile_damage;
import star.plant_database;
import star.parallax;
import star.game_test;
import star.root;
import star.damage_types;
import star.projectile;
import star.rect;

#include "gtest/gtest.h"

import star.weather;

using namespace Star;

namespace {

static Json weather_config() {
    return JsonObject{{"name", "testWeather"}, {"duration", JsonArray{40, 100}}};
}

std::expected<std::unique_ptr<Root>, StarException>
isolated_asset_root(GameTest& fixture, String const& directory, String const& overlay) {
    auto preload = File::write_file(String("[]"), File::relative_to(overlay, "preload.config"));
    if (!preload)
        return std::unexpected(std::move(preload.error()));
    auto settings = fixture.root_settings();
    settings.assetDirectories.clear();
    settings.assetSources = {overlay};
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    return Root::create(std::move(settings));
}

}  // namespace

const GameTestRegistration WEATHER_NO_PARALLAX("WeatherTest", "NoParallax", [](GameTest& fixture) {
    auto weather = WeatherType::create(fixture.root(), weather_config());
    ASSERT_TRUE(weather);

    EXPECT_FALSE(weather->parallax);
    auto stored = weather->to_json();
    ASSERT_TRUE(stored);
    auto parallax = stored->get("parallax");
    ASSERT_TRUE(parallax);
    EXPECT_TRUE(parallax->is_null());
    auto roundTrip = WeatherType::create(fixture.root(), *stored);
    ASSERT_TRUE(roundTrip);
    EXPECT_FALSE(roundTrip->parallax);
});

const GameTestRegistration
    WEATHER_EMPTY_PARALLAX("WeatherTest", "EmptyParallax", [](GameTest& fixture) {
        auto config = weather_config().set("parallax", "");
        ASSERT_TRUE(config);
        auto weather = WeatherType::create(fixture.root(), *config);
        ASSERT_TRUE(weather);

        EXPECT_FALSE(weather->parallax);
    });

const GameTestRegistration
    WEATHER_SHORTHAND_PARALLAX("WeatherTest", "ShorthandParallax", [](GameTest& fixture) {
        auto config = weather_config().set("parallax", "rain");
        ASSERT_TRUE(config);
        auto weather = WeatherType::create(fixture.root(), *config);
        ASSERT_TRUE(weather);

        ASSERT_TRUE(weather->parallax);
        EXPECT_EQ(*weather->parallax, "/parallax/weather/rain.parallax");

        auto stored = weather->to_json();
        ASSERT_TRUE(stored);
        auto roundTrip = WeatherType::create(fixture.root(), *stored);
        ASSERT_TRUE(roundTrip);
        ASSERT_TRUE(roundTrip->parallax);
        EXPECT_EQ(*roundTrip->parallax, "/parallax/weather/rain.parallax");
    });

const GameTestRegistration
    WEATHER_ABSOLUTE_PARALLAX("WeatherTest", "AbsoluteParallax", [](GameTest& fixture) {
        auto config = weather_config().set("parallax", "/custom/weather/storm.parallax");
        ASSERT_TRUE(config);
        auto weather = WeatherType::create(fixture.root(), *config);
        ASSERT_TRUE(weather);

        ASSERT_TRUE(weather->parallax);
        EXPECT_EQ(*weather->parallax, "/custom/weather/storm.parallax");
    });

const GameTestRegistration WEATHER_CONFIG_SEMANTICS(
    "WeatherTest", "ConfigPreservesListAndParameterSemantics", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto base = weather_config();
        auto nullLists = base.set_all(JsonObject{{"particles", Json()}, {"projectiles", Json()}});
        ASSERT_TRUE(nullLists);
        Json sparse = JsonObject{{"name", "sparse"}, {"duration", JsonArray{40, 100}}};
        for (auto const& config : {sparse, base, *nullLists}) {
            auto weather = WeatherType::create(root, config);
            ASSERT_TRUE(weather) << weather.error().what();
            EXPECT_TRUE(weather->particles.empty());
            EXPECT_TRUE(weather->projectiles.empty());
            EXPECT_TRUE(weather->weatherNoises.empty());
            EXPECT_TRUE(weather->statusEffects.empty());
        }
        for (std::string_view key :
             {"particles", "projectiles", "weatherNoises", "statusEffects"}) {
            SCOPED_TRACE(key);
            auto wrongType = base.set(key, JsonObject());
            ASSERT_TRUE(wrongType);
            EXPECT_FALSE(WeatherType::create(root, *wrongType));
        }
        for (std::string_view key : {"weatherNoises", "statusEffects"}) {
            SCOPED_TRACE(key);
            auto explicitNull = base.set(key, Json());
            ASSERT_TRUE(explicitNull);
            EXPECT_FALSE(WeatherType::create(root, *explicitNull));
        }

        auto complete = base.set_all(
            JsonObject{{"particles",
                        JsonArray{JsonObject{{"particle", JsonObject()}, {"density", 1}}}},
                       {"projectiles", JsonArray{JsonObject{{"projectile", "grenade"},
                                                            {"velocity", JsonArray{2, -3}},
                                                            {"ratePerX", 1.25},
                                                            {"spawnAboveRegion", 7},
                                                            {"spawnHorizontalPad", 2}}}}});
        ASSERT_TRUE(complete);
        for (auto const& parameters :
             std::initializer_list<Json>{Json(), JsonArray{1}, "invalid", 7, false,
                                         JsonObject{{"power", 9}}}) {
            auto config = complete->set_path("projectiles[0].parameters", parameters);
            ASSERT_TRUE(config) << config.error().what();
            auto weather = WeatherType::create(root, *config);
            ASSERT_TRUE(weather) << weather.error().what();
            ASSERT_EQ(weather->projectiles.size(), 1u);
            EXPECT_EQ(weather->projectiles.front().parameters, parameters);
        }
        for (std::string_view path :
             {"name", "duration", "particles[0].particle", "particles[0].density",
              "projectiles[0].projectile", "projectiles[0].velocity", "projectiles[0].ratePerX",
              "projectiles[0].spawnAboveRegion", "projectiles[0].spawnHorizontalPad"}) {
            SCOPED_TRACE(path);
            auto missing = complete->erase_path(path);
            ASSERT_TRUE(missing) << missing.error().what();
            auto missingWeather = WeatherType::create(root, *missing);
            ASSERT_FALSE(missingWeather);
            auto explicitNull = complete->set_path(path, Json());
            ASSERT_TRUE(explicitNull) << explicitNull.error().what();
            EXPECT_FALSE(WeatherType::create(root, *explicitNull));
        }
    });

const GameTestRegistration WEATHER_TYPE_LEGACY_WIRE(
    "WeatherTest", "LegacyTypeWireIsAtomicAndKeepsLocalParallax", [](GameTest&) {
        WeatherType source;
        source.name = "transmitted";
        Particle particle;
        particle.type = Particle::Type::Text;
        particle.string = "sleet";
        particle.size = particle.baseSize = 3;
        source.particles = {{particle, 0.625f, true}};
        source.projectiles = {{"grenade", JsonObject{{"power", 9}}, {2, -3}, 1.25f, 7, 2, 0.5f}};
        source.maximumWind = 4.25f;
        source.duration = {12, 19};
        source.weatherNoises = {"thunder"};
        source.statusEffects = {"shock", "wet"};
        source.parallax = "/transmitted.parallax";

        // Assemble the legacy record independently of WeatherType's stream operators.
        DataStreamBuffer wire;
        ASSERT_TRUE(wire << String("transmitted"));
        ASSERT_TRUE(wire.write_vlq_u(1));
        ASSERT_TRUE(wire << particle << 0.625f << true);
        ASSERT_TRUE(wire.write_vlq_u(1));
        ASSERT_TRUE(wire << String("grenade") << Json(JsonObject{{"power", 9}}) << 2.0f << -3.0f
                         << 1.25f << 7 << 2 << 0.5f);
        ASSERT_TRUE(wire << 4.25f << 12.0f << 19.0f);
        ASSERT_TRUE(wire.write_vlq_u(1));
        ASSERT_TRUE(wire << String("thunder"));
        ASSERT_TRUE(wire.write_vlq_u(2));
        ASSERT_TRUE(wire << String("shock") << String("wet"));
        auto bytes = wire.take_data();
        auto encoded = DataStreamBuffer::serialize(source);
        ASSERT_TRUE(encoded) << encoded.error().what();
        EXPECT_EQ(*encoded, bytes);

        WeatherType destination = source;
        destination.name = "retained";
        destination.particles.front().particle.string = "rain";
        destination.particles.front().particle.baseSize = 9;
        destination.particles.front().density = 2;
        destination.particles.front().autoRotate = false;
        destination.projectiles = {{"old", Json(), {-4, 5}, 0.25f, 3, 1, -0.5f}};
        destination.maximumWind = 1;
        destination.duration = {3, 5};
        destination.weatherNoises = {"rain"};
        destination.statusEffects = {"oldEffect"};
        destination.parallax = "/local.parallax";
        auto retained = destination.to_json();
        ASSERT_TRUE(retained);
        for (std::size_t n = 0; n < bytes.size(); ++n) {
            SCOPED_TRACE(n);
            ASSERT_FALSE(DataStreamBuffer::deserialize(destination, bytes.span().first(n)));
            auto afterFailure = destination.to_json();
            ASSERT_TRUE(afterFailure) << afterFailure.error().what();
            ASSERT_EQ(*afterFailure, *retained);
            EXPECT_EQ(destination.particles.front().particle.baseSize, 9);
        }

        ASSERT_TRUE(DataStreamBuffer::deserialize(destination, bytes.span()));
        source.parallax = "/local.parallax";
        auto restored = destination.to_json();
        auto expected = source.to_json();
        ASSERT_TRUE(restored) << restored.error().what();
        ASSERT_TRUE(expected) << expected.error().what();
        ASSERT_EQ(*restored, *expected);
        EXPECT_EQ(destination.particles.front().particle.baseSize, particle.size);
    });

const GameTestRegistration WEATHER_CLIENT_RESOLUTION(
    "WeatherTest", "ClientResolutionFollowsPoolAndBiomeCatalog", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        ASSERT_TRUE(File::write_file(
            String(R"({"name":"first","duration":[10,10],"statusEffects":["first-effect"],
                       "particles":[{"density":1,"particle":{"type":"textured","image":"first.png"}}]})"),
            File::relative_to(overlay, "first.weather")));
        auto secondPath = File::relative_to(overlay, "second.weather");
        ASSERT_TRUE(File::write_file(
            String(R"({"name":"second","duration":[10,10],"statusEffects":["second-effect"]})"),
            secondPath));
        auto isolated = isolated_asset_root(fixture, *directory, overlay);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto server = ServerWeather::create(root);
        auto client = ClientWeather::create(root);
        ASSERT_TRUE(server && client);
        WorldGeometry geometry(100, 100);
        (*client)->setup(geometry, {});

        std::uint64_t version = 0;
        auto publish = [&](String const& name) {
            WeatherPool pool;
            ASSERT_TRUE(pool.insert(1.0, name));
            (*server)->setup(std::move(pool), 0, geometry, {});
            ASSERT_TRUE((*server)->set_weather_index(0, true));
            auto packet = (*server)->write_update(version);
            ASSERT_TRUE(packet) << packet.error().what();
            ASSERT_TRUE((*client)->read_update(packet->first, {}));
            version = packet->second;
        };
        publish("first");
        for (int tick = 0; tick < 2; ++tick) {
            auto updated = (*client)->update(0);
            ASSERT_TRUE(updated) << updated.error().what();
            EXPECT_EQ((*client)->status_effects(), StringList{"first-effect"});
        }
        publish("second");  // The index stays 0 but belongs to a different pool.
        ASSERT_TRUE((*client)->update(0));
        EXPECT_EQ((*client)->status_effects(), StringList{"second-effect"});

        ASSERT_TRUE(
            File::write_file(String(R"({"name":"second","duration":"invalid"})"), secondPath));
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        (*assets)->hot_reload();
        ASSERT_TRUE((*client)->update(0));  // Only Root reload replaces the biome catalog.
        EXPECT_EQ((*client)->status_effects(), StringList{"second-effect"});
        ASSERT_TRUE(root.reload());
        for (int attempt = 0; attempt < 2; ++attempt) {
            EXPECT_FALSE((*client)->update(0));
            EXPECT_EQ((*client)->status_effects(), StringList{"second-effect"});
        }
        ASSERT_TRUE(File::write_file(
            String(R"({"name":"second","duration":[10,10],"statusEffects":["reloaded-effect"]})"),
            secondPath));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE((*client)->update(0));
        EXPECT_EQ((*client)->status_effects(), StringList{"reloaded-effect"});
    });

const GameTestRegistration WEATHER_ANIMATED_RESOLUTION(
    "WeatherTest", "AnimatedResolutionKeepsVariantAndSpawnDrawOrder", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        ASSERT_TRUE(File::write_file(String(R"({"name":"animated","duration":[10,10],
              "particles":[{"density":1,"particle":{"type":"animated","animation":"rain.animation"}}]})"),
                                     File::relative_to(overlay, "animated.weather")));
        auto writeAnimation = [&](String const& frames, int variants) {
            auto config = Json(JsonObject{{"frames", frames},
                                          {"frameNumber", 4},
                                          {"variants", variants},
                                          {"centered", false}})
                              .repr();
            return config &&
                   File::write_file(*config, File::relative_to(overlay, "rain.animation"));
        };
        ASSERT_TRUE(writeAnimation("/original.png", 8));
        auto isolated = isolated_asset_root(fixture, *directory, overlay);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto server = ServerWeather::create(root);
        auto client = ClientWeather::create(root);
        ASSERT_TRUE(server && client);
        WorldGeometry geometry(100, 100);
        WeatherPool pool;
        ASSERT_TRUE(pool.insert(1.0, String("animated")));
        (*server)->setup(std::move(pool), 10, geometry, {});
        ASSERT_TRUE((*server)->set_weather_index(0, true));
        auto packet = (*server)->write_update(0);
        ASSERT_TRUE(packet);
        (*client)->setup(geometry, {});
        ASSERT_TRUE((*client)->read_update(packet->first, {}));

        constexpr std::uint64_t SEED = 73;
        root.random().seed(SEED);
        RandomSource oracle(SEED);
        for (int tick = 0; tick < 2; ++tick) {
            ASSERT_TRUE((*client)->update(0));
            (void)oracle.uniform_uint(7);
        }
        EXPECT_TRUE((*client)->pull_new_particles().empty());
        EXPECT_EQ(root.random().next_u64(), oracle.next_u64());
        (*client)->set_visible_region({20, 1, 21, 2});
        ASSERT_TRUE((*client)->update(0));  // Underground does not resolve an animation.
        EXPECT_TRUE((*client)->pull_new_particles().empty());
        EXPECT_EQ(root.random().next_u64(), oracle.next_u64());

        auto sample = [&](int x, String const& sheet, std::uint64_t maxVariant) {
            (*client)->set_visible_region({x, 20, x + 1, 21});
            auto updated = (*client)->update(0);
            ASSERT_TRUE(updated) << updated.error().what();
            auto variant = oracle.uniform_uint(maxVariant);
            (void)oracle.uniform_float();  // Stochastic rounding precedes the position draws.
            Vec2F expectedPosition{x + oracle.uniform_float(), 20 + oracle.uniform_float()};
            auto particles = (*client)->pull_new_particles();
            ASSERT_EQ(particles.size(), 1u);
            EXPECT_EQ(particles.front().position, expectedPosition);
            ASSERT_TRUE(particles.front().animation);
            particles.front().animation->update(0.0f);
            auto drawable = particles.front().animation->drawable(1);
            ASSERT_TRUE(drawable) << drawable.error().what();
            ASSERT_TRUE(drawable->is_image());
            EXPECT_EQ(AssetPath::join(drawable->image_part().image),
                      sheet + ":" + String(std::to_string(variant * 4)));
            EXPECT_EQ(root.random().next_u64(), oracle.next_u64());
        };
        sample(20, "/original.png", 7);
        sample(22, "/original.png", 7);
        ASSERT_TRUE(writeAnimation("/broken.png", 0));
        (*assets)->hot_reload();
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto updated = (*client)->update(0);
            ASSERT_FALSE(updated);
            EXPECT_TRUE(std::string_view(updated.error().what()).contains("variants"));
            EXPECT_TRUE((*client)->pull_new_particles().empty());
            EXPECT_EQ(root.random().next_u64(), oracle.next_u64());
        }
        ASSERT_TRUE(writeAnimation("/repaired.png", 2));
        (*assets)->hot_reload();
        sample(24, "/repaired.png", 1);
    });

const GameTestRegistration WEATHER_SERVER_TIMING(
    "WeatherTest", "TimingFollowsAssetReloadsAndRetriesErrors", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        ASSERT_TRUE(File::write_file(String(R"({"name":"timed","duration":[10,10]})"),
                                     File::relative_to(overlay, "timed.weather")));
        auto writeTiming = [&](Json warmup, double cooldown) {
            auto config = Json(JsonObject{{"weatherWarmupTime", std::move(warmup)},
                                          {"weatherCooldownTime", cooldown}})
                              .repr();
            return config &&
                   File::write_file(*config, File::relative_to(overlay, "weather.config"));
        };
        ASSERT_TRUE(writeTiming(8, 10));
        auto isolated = isolated_asset_root(fixture, *directory, overlay);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto server = ServerWeather::create(root);
        ASSERT_TRUE(server);
        WeatherPool pool;
        ASSERT_TRUE(pool.insert(1.0, String("timed")));
        (*server)->setup(std::move(pool), 0, WorldGeometry(100, 100), {});
        ASSERT_TRUE((*server)->update(2));
        EXPECT_FLOAT_EQ((*server)->weather_intensity(), 0.25f);
        ASSERT_TRUE((*server)->update(4));
        EXPECT_FLOAT_EQ((*server)->weather_intensity(), 0.6f);

        ASSERT_TRUE(writeTiming(12, 10));
        ASSERT_TRUE(root.reload());  // A replacement Assets instance starts at the same epoch.
        ASSERT_TRUE((*server)->update(0));
        EXPECT_FLOAT_EQ((*server)->weather_intensity(), 0.5f);
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        ASSERT_TRUE(writeTiming(16, 12));
        (*assets)->hot_reload();
        ASSERT_TRUE((*server)->update(0));
        EXPECT_FLOAT_EQ((*server)->weather_intensity(), 0.375f);
        ASSERT_TRUE((*server)->update(2));
        EXPECT_FLOAT_EQ((*server)->weather_intensity(), 1.0f / 3.0f);

        ASSERT_TRUE(writeTiming("invalid", 16));
        (*assets)->hot_reload();
        for (int attempt = 0; attempt < 2; ++attempt) {
            EXPECT_FALSE((*server)->update(0));
            EXPECT_FLOAT_EQ((*server)->weather_intensity(), 1.0f / 3.0f);
        }
        ASSERT_TRUE(writeTiming(16, 16));
        (*assets)->hot_reload();
        ASSERT_TRUE((*server)->update(0));
        EXPECT_FLOAT_EQ((*server)->weather_intensity(), 0.25f);
    });

const GameTestRegistration WEATHER_COMPLETE_STATE_RESTORES_AFTER_LOCAL_CLEAR(
    "WeatherTest", "CompleteStateRestoresAfterLocalClear", [](GameTest& fixture) {
        WeatherPool pool;
        ASSERT_TRUE(pool.insert(1.0, String("rain")));
        WorldGeometry geometry(Vec2U(1000, 1000));

        auto server = ServerWeather::create(fixture.root());
        ASSERT_TRUE(server);
        (*server)->setup(pool, 0, geometry, {});
        ASSERT_TRUE((*server)->set_weather("rain", true));
        auto update = (*server)->write_update(0);
        ASSERT_TRUE(update);

        auto client = ClientWeather::create(fixture.root());
        ASSERT_TRUE(client);
        (*client)->setup(geometry, {});
        (*client)->set_visible_region({0, 100, 100, 200});
        ASSERT_TRUE((*client)->read_update(update->first, {}));
        ASSERT_TRUE((*client)->update(0));
        EXPECT_FALSE((*client)->status_effects().empty());

        // Narrow the viewport while exposing strips above and below the old one.
        // Rain must not be emitted across the old viewport's wider x range.
        (void)(*client)->pull_new_particles();
        (*client)->set_visible_region({40, 50, 60, 250});
        ASSERT_TRUE((*client)->update(0));
        auto particles = (*client)->pull_new_particles();
        ASSERT_FALSE(particles.empty());
        for (auto const& particle : particles) {
            EXPECT_GE(particle.position[0], 40);
            EXPECT_LE(particle.position[0], 60);
        }

        ASSERT_TRUE((*client)->clear());
        EXPECT_TRUE((*client)->status_effects().empty());

        ASSERT_TRUE((*client)->read_update(update->first, {}));
        (*client)->set_visible_region({0, 100, 100, 200});
        ASSERT_TRUE((*client)->update(0));
        EXPECT_FALSE((*client)->status_effects().empty());
    });

const GameTestRegistration
    WEATHER_PEER_VERSIONS("WeatherTest", "PoolReplacementAndLaggingPeersKeepIndependentVersions",
                          [](GameTest& fixture) {
                              auto server = ServerWeather::create(fixture.root());
                              auto fast = ClientWeather::create(fixture.root());
                              auto slow = ClientWeather::create(fixture.root());
                              ASSERT_TRUE(server && fast && slow);
                              WorldGeometry geometry(Vec2U(1000, 1000));
                              WeatherPool original;
                              ASSERT_TRUE(original.insert(1.0, String("rain")));
                              (*server)->setup(std::move(original), 0, geometry, {});
                              ASSERT_TRUE((*server)->set_weather("rain", true));

                              std::uint64_t fastVersion = 0, slowVersion = 0;
                              auto receive = [&](ClientWeather& client, std::uint64_t& version,
                                                 std::optional<String> const& expectedName) {
                                  auto packet = (*server)->write_update(version);
                                  ASSERT_TRUE(packet) << packet.error().what();
                                  ASSERT_FALSE(packet->first.empty());
                                  ASSERT_TRUE(client.read_update(packet->first, {}));
                                  version = packet->second;
                                  auto name = client.active_weather();
                                  ASSERT_TRUE(name) << name.error().what();
                                  EXPECT_EQ(*name, expectedName);
                              };
                              receive(**fast, fastVersion, String("rain"));
                              receive(**slow, slowVersion, String("rain"));
                              ASSERT_TRUE((*server)->set_weather_index(10, true));
                              receive(**fast, fastVersion, {});

                              WeatherPool replacement;
                              ASSERT_TRUE(replacement.insert(1.0, String("unused")));
                              ASSERT_TRUE(replacement.insert(1.0, String("rain")));
                              (*server)->setup(std::move(replacement), 50, geometry, {});
                              ASSERT_TRUE((*server)->set_weather("rain", true));
                              receive(**fast, fastVersion, String("rain"));
                              auto unchanged = (*server)->write_update(fastVersion);
                              ASSERT_TRUE(unchanged);
                              EXPECT_TRUE(unchanged->first.empty());
                              receive(**slow, slowVersion, String("rain"));
                              EXPECT_FLOAT_EQ((*slow)->wind(), (*server)->wind());

                              // Switching domains requests a full packet, even if the peer was up to date.
                              ASSERT_TRUE((*fast)->clear());
                              fastVersion = 0;
                              receive(**fast, fastVersion, String("rain"));
                          });

const GameTestRegistration
    PARALLAX_WIND_SETTINGS_DEFAULT_OFF("ParallaxTest", "WindSettingsDefaultOff", [](GameTest&) {
        ParallaxLayer layer;
        auto restored = ParallaxLayer::create(layer.store());
        ASSERT_TRUE(restored);

        EXPECT_FALSE(restored->followsWind);
        EXPECT_FALSE(restored->windSpeedMultiplier);
    });

const GameTestRegistration
    PARALLAX_WIND_SETTINGS_ROUND_TRIP("ParallaxTest", "WindSettingsRoundTrip", [](GameTest&) {
        ParallaxLayer layer;
        layer.followsWind = true;
        layer.windSpeedMultiplier = 0.25f;
        auto restored = ParallaxLayer::create(layer.store());
        ASSERT_TRUE(restored);

        EXPECT_TRUE(restored->followsWind);
        ASSERT_TRUE(restored->windSpeedMultiplier);
        EXPECT_FLOAT_EQ(*restored->windSpeedMultiplier, 0.25f);
    });

const GameTestRegistration
    PARALLAX_FIXED_SEED_GENERATION("ParallaxTest", "FixedSeedGeneration", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto base = File::relative_to(overlay, "parallax/images/fixture/varied/base");
        ASSERT_TRUE(File::create_directories(base));
        Buffer buffer;
        ASSERT_TRUE(Image(13, 7, PixelFormat::RGBA32).write_png(fixture.root().logger(), buffer));
        ASSERT_TRUE(File::write_file(buffer.take_data(), File::relative_to(base, "1.png")));
        ASSERT_TRUE(File::write_file(String(R"({
    "verticalOrigin": 3,
    "layers": [
      {"kind":"frequency-skip", "frequency":0.5},
      {"kind":"fixture/plain", "frequency":0.7, "parallax":2, "noRandomOffset":true,
        "minSpeed":0, "maxSpeed":8, "directives":"flipx"},
      {"kind":"foliage/no-tree"},
      {"kind":"fixture/varied", "frequency":0.01, "parallax":[1,3], "baseCount":3, "modCount":2,
        "offset":[2,5], "minSpeed":[0,0], "maxSpeed":[8,4], "directives":"?flipy",
        "frameNumber":3, "frameOffset":-1, "animationCycle":3, "repeatY":true, "tileLimitTop":6, "fadePercent":0.125},
      {"kind":"fixture/far", "parallax":[-2,10], "noRandomOffset":true, "nohueshift":true}
    ]
  })"),
                                     File::relative_to(overlay, "fixed.parallax")));
        auto root = isolated_asset_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto generated = Parallax::create(**root, "/fixed.parallax", 42, 4.0f, 15.0f);
        ASSERT_TRUE(generated) << generated.error().what();

        auto const& layers = (*generated)->layers();
        ASSERT_EQ(layers.size(), 3u);
        auto const& far = layers[0];
        auto const& plain = layers[1];
        auto const& varied = layers[2];
        EXPECT_EQ(far.textures, (StringList{"/parallax/images/fixture/far/base/1.png"}));
        EXPECT_EQ(far.parallaxValue, Vec2F(-2, 10));
        EXPECT_EQ(far.zLevel, 8.0f);
        EXPECT_TRUE(far.directives.empty());
        EXPECT_EQ(plain.textures, (StringList{"/parallax/images/fixture/plain/base/1.png"}));
        EXPECT_EQ(plain.parallaxValue, Vec2F(2, 2));
        EXPECT_EQ(plain.zLevel, 4.0f);
        EXPECT_EQ(plain.verticalOrigin, 7.0f);
        EXPECT_EQ(plain.parallaxOffset, Vec2F(0, 0));
        EXPECT_FLOAT_EQ(plain.speed[0], 3.62977314f);
        EXPECT_EQ(plain.speed[1], 0.0f);
        EXPECT_EQ(plain.directives.string(), "flipx?hueshift=15");
        EXPECT_EQ(varied.textures, (StringList{"/parallax/images/fixture/varied/base/1.png",
                                               "/parallax/images/fixture/varied/mod/2.png"}));
        EXPECT_EQ(varied.parallaxValue, Vec2F(1, 3));
        EXPECT_EQ(varied.zLevel, plain.zLevel);
        EXPECT_EQ(varied.parallaxOffset, Vec2F(6, 5));
        EXPECT_FLOAT_EQ(varied.speed[0], 2.52928948f);
        EXPECT_FLOAT_EQ(varied.speed[1], 2.16429925f);
        EXPECT_EQ(varied.directives.string(), "?flipy?hueshift=15");
        EXPECT_EQ(varied.tileLimitTop, 6.0f);
        EXPECT_EQ(varied.frameNumber, 3u);
        EXPECT_EQ(varied.frameOffset, -1);
        EXPECT_EQ(varied.animationCycle, 3.0f);

        ASSERT_TRUE((*generated)->fade_to_sky_color(Color::rgba(0x11, 0x22, 0x33, 0x44)));
        EXPECT_EQ(plain.directives.string(), "flipx?hueshift=15");
        EXPECT_TRUE(
            varied.directives.string().utf8().starts_with("?flipy?hueshift=15?fade=112233="));

        auto stored = (*generated)->store();
        ASSERT_TRUE(stored);
        auto restored = Parallax::create(**root, *stored);
        ASSERT_TRUE(restored) << restored.error().what();
        auto roundTrip = (*restored)->store();
        ASSERT_TRUE(roundTrip);
        EXPECT_EQ(*roundTrip, *stored);
    });

const GameTestRegistration
    PARALLAX_JSON_NUMERIC_BOUNDS("ParallaxTest", "JsonNumericBounds", [](GameTest&) {
        ParallaxLayer layer;
        layer.textures = {"/legacy.png"};
        layer.parallaxValue = {-2.0f, 3.0f};
        layer.speed = {4.0f, -1.5f};
        layer.frameNumber = 3;
        layer.frameOffset = -1;
        layer.animationCycle = 3.0f;
        layer.alpha = 0.125f;
        auto store = layer.store();
        EXPECT_EQ(store.contains("alpha"), false);

        auto restored = ParallaxLayer::create(store);
        ASSERT_TRUE(restored);
        EXPECT_EQ(restored->store(), store);
        EXPECT_EQ(restored->alpha, 1.0f);
        EXPECT_EQ(restored->animation_frame(-0.5), 2u);
        EXPECT_EQ(restored->animation_frame(0.0), 2u);
        EXPECT_EQ(restored->animation_frame(1.0), 0u);
        EXPECT_EQ(restored->animation_frame(2.0), 1u);
        EXPECT_EQ(restored->animation_frame(3.0), 2u);
        EXPECT_EQ(restored->animation_frame(1.0e300),
                  restored->animation_frame(std::fmod(1.0e300, 3.0)));
        restored->frameOffset = std::numeric_limits<int>::min();
        EXPECT_EQ(restored->animation_frame(0.0), 1u);
        restored->frameOffset = std::numeric_limits<int>::max();
        EXPECT_EQ(restored->animation_frame(2.0), 0u);

        auto legacyZero = store.set("frameNumber", 0);
        ASSERT_TRUE(legacyZero);
        auto staticLayer = ParallaxLayer::create(*legacyZero);
        ASSERT_TRUE(staticLayer);
        EXPECT_EQ(staticLayer->store(), *legacyZero);
        EXPECT_EQ(staticLayer->animation_frame(1.0), 0u);

        auto beyondInt = std::int64_t(std::numeric_limits<int>::max()) + 1;
        std::initializer_list<std::pair<String, Json>> invalid{{"frameNumber", -1},
                                                               {"frameNumber", beyondInt},
                                                               {"frameOffset", beyondInt},
                                                               {"animationCycle", 0},
                                                               {"animationCycle", -1},
                                                               {"animationCycle", 0x1p-149},
                                                               {"animationCycle", 1e39},
                                                               {"parallaxValue", JsonArray{0, 1}},
                                                               {"parallaxValue",
                                                                JsonArray{1, 1e39}},
                                                               {"zLevel", 1e39},
                                                               {"verticalOrigin", 1e39},
                                                               {"parallaxOffset",
                                                                JsonArray{0, 1e39}},
                                                               {"speedY", 1e39},
                                                               {"tileLimitTop", 1e39},
                                                               {"windSpeedMultiplier", 1e39}};
        for (auto const& [key, value] : invalid) {
            auto malformed = store.set(key, value);
            ASSERT_TRUE(malformed);
            auto loaded = ParallaxLayer::create(*malformed);
            ASSERT_FALSE(loaded) << key.utf8();
        }
    });

const GameTestRegistration PARALLAX_ASSET_NUMERIC_BOUNDS(
    "ParallaxTest", "AssetNumericBoundsWithLayerContext", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto beyondInt = std::int64_t(std::numeric_limits<int>::max()) + 1;
        Json settings = JsonObject{{"kind", "bad-layer"},
                                   {"parallax", 2},
                                   {"noRandomOffset", true},
                                   {"frameNumber", 3}};
        std::initializer_list<std::pair<String, Json>> invalid{{"baseCount", 0},
                                                               {"baseCount", beyondInt},
                                                               {"modCount", -1},
                                                               {"modCount", beyondInt},
                                                               {"frameNumber", -1},
                                                               {"frameNumber", 0},
                                                               {"frameNumber", beyondInt},
                                                               {"frameOffset", beyondInt},
                                                               {"animationCycle", 0},
                                                               {"animationCycle", 0x1p-149},
                                                               {"animationCycle", 1e39},
                                                               {"parallax", 0},
                                                               {"parallax", JsonArray{1, 1e39}},
                                                               {"frequency", 1e39}};
        std::size_t index = 0;
        for (auto const& [key, value] : invalid) {
            auto malformed = settings.set(key, value);
            ASSERT_TRUE(malformed);
            auto contents = Json(JsonObject{{"layers", JsonArray{*malformed}}}).repr();
            ASSERT_TRUE(contents);
            auto filename = String(Star::format("invalid-{}.parallax", index++));
            ASSERT_TRUE(File::write_file(*contents, File::relative_to(overlay, filename)));
        }
        auto root = isolated_asset_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        index = 0;
        for (auto const& [key, value] : invalid) {
            auto path = String(Star::format("/invalid-{}.parallax", index++));
            auto loaded = Parallax::create(**root, path, 42, 0.0f, 0.0f);
            ASSERT_FALSE(loaded) << key.utf8();
            auto const& message = loaded.error().what();
            EXPECT_NE(message.find(path.utf8()), std::string::npos) << message;
            EXPECT_NE(message.find("bad-layer"), std::string::npos) << message;
            EXPECT_NE(message.find(key.utf8()), std::string::npos) << message;
        }
    });

const GameTestRegistration
    PARALLAX_LAYER_LEGACY_WIRE("ParallaxTest", "LegacyLayerWireIsAtomic", [](GameTest&) {
        // Big-endian legacy bytes: includes alpha, but not frame count, offset, or cycle.
        static constexpr char WIRE[] =
            "\x02\x04"
            "base"
            "\x03"
            "mod"
            "\x06"
            "?flipx"
            "\x3f\x00\x00\x00\x40\x00\x00\x00\xc0\x80\x00\x00"
            "\x01\x00\x01\x40\xf0\x00\x00\x00"
            "\x41\x40\x00\x00\xc0\x00\x00\x00\x40\x40\x00\x00\xbe\x80\x00\x00"
            "\x03"
            "day"
            "\x40\xc8\x00\x00\xbf\x80\x00\x00"
            "\x01\x01\x3e\x80\x00\x00\x01\x00\x3e\x00\x00\x00";
        auto bytes = std::span(WIRE).first(sizeof(WIRE) - 1);
        ParallaxLayer expected;
        expected.textures = {"base", "mod"};
        expected.directives = String("?flipx");
        expected.alpha = 0.5f;
        expected.parallaxValue = {2, -4};
        expected.repeat = {1, 0};
        expected.tileLimitTop = 7.5f;
        expected.verticalOrigin = 12;
        expected.zLevel = -2;
        expected.parallaxOffset = {3, -0.25f};
        expected.timeOfDayCorrelation = "day";
        expected.speed = {6.25f, -1};
        expected.followsWind = true;
        expected.windSpeedMultiplier = 0.25f;
        expected.unlit = true;
        expected.fadePercent = 0.125f;

        ParallaxLayer destination;
        destination.textures = {"retained"};
        destination.alpha = 0.75f;
        destination.tileLimitBottom = -3.0f;
        destination.frameNumber = 12;
        destination.frameOffset = -20;
        destination.animationCycle = 8.0f;
        auto retained = destination.store();
        for (std::size_t n = 0; n < bytes.size(); ++n) {
            auto decoded = DataStreamBuffer::deserialize(destination, bytes.first(n));
            ASSERT_FALSE(decoded) << n;
            EXPECT_EQ(destination.store(), retained) << n;
            EXPECT_EQ(destination.alpha, 0.75f) << n;
        }
        ASSERT_TRUE(DataStreamBuffer::deserialize(destination, bytes));
        EXPECT_EQ(destination.store(), expected.store());
        EXPECT_EQ(destination.alpha, expected.alpha);

        expected.frameNumber = 7;
        expected.frameOffset = -2;
        expected.animationCycle = 6.0f;
        auto encoded = DataStreamBuffer::serialize(expected);
        ASSERT_TRUE(encoded);
        EXPECT_EQ(*encoded, ByteArray(bytes));
    });

namespace {

std::expected<std::unique_ptr<Root>, StarException>
weather_spawn_fixture_root(GameTest& fixture, String const& directory) {
    auto overlay = File::relative_to(directory, "assets");
    auto created = File::create_directory(overlay);
    if (!created)
        return std::unexpected(std::move(created.error()));

    String contents(R"({
          "name":"weatherSpawnFixture", "duration":[10,10], "maximumWind":2,
          "projectiles":[
            {"projectile":"grenade", "parameters":{}, "velocity":[2,-3], "ratePerX":2.25,
             "spawnAboveRegion":6, "spawnHorizontalPad":0, "windAffectAmount":0.5},
            {"projectile":"grenade", "parameters":{}, "velocity":[0,-5], "ratePerX":3.25,
             "spawnAboveRegion":0, "spawnHorizontalPad":0, "windAffectAmount":1},
            {"projectile":"grenade", "parameters":{}, "velocity":[4,-2], "ratePerX":1.75,
             "spawnAboveRegion":6, "spawnHorizontalPad":1}
          ],
          "particles":[
            {"particle":{"type":"text","text":"a rotating weather particle",
                         "position":[1.25,3.5],"velocity":[6,4],"rotation":15},
             "density":0.875,"autoRotate":true},
            {"particle":{"type":"text","text":"a stationary rotation particle",
                         "position":[-0.75,4.25],"velocity":[-2,-2],"rotation":30},
             "density":0.625,"autoRotate":false}
          ]
        })");
    auto written = File::write_file(contents, File::relative_to(overlay, "spawn-fixture.weather"));
    if (!written)
        return std::unexpected(std::move(written.error()));

    auto config = Json::parse(contents);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto omitted = config->erase_path("projectiles[0].parameters");
    if (!omitted)
        return std::unexpected(std::move(omitted.error()));
    auto named = omitted->set("name", "weatherSpawnFixtureOmitted");
    if (!named)
        return std::unexpected(std::move(named.error()));
    auto omittedContents = named->repr();
    if (!omittedContents)
        return std::unexpected(std::move(omittedContents.error()));
    auto omittedWritten =
        File::write_file(*omittedContents,
                         File::relative_to(overlay, "spawn-fixture-omitted.weather"));
    if (!omittedWritten)
        return std::unexpected(std::move(omittedWritten.error()));

    auto settings = fixture.root_settings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    return Root::create(std::move(settings));
}

bool spawn_effects_active(Vec2I const& position) {
    return (position[0] + position[1]) % 3 != 0;
}

float spawn_fixture_count(RandomSource& random, float count) {
    float whole = std::floor(count);
    return random.uniform_float() > count - whole ? whole : std::ceil(count);
}

Vec2F spawn_fixture_position(RandomSource& random, RectF const& zone) {
    return {random.uniform_float() * zone.width() + zone.x_min(),
            random.uniform_float() * zone.height() + zone.y_min()};
}

}  // namespace

const GameTestRegistration WEATHER_PROJECTILE_OVERLAP_AND_SEAM(
    "WeatherTest", "ProjectileSpawnPreservesOrderedOverlapAndSeam", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = weather_spawn_fixture_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto server = ServerWeather::create(**root);
        ASSERT_TRUE(server) << server.error().what();
        WeatherPool pool;
        constexpr std::array<std::string_view, 2> NAMES{"weatherSpawnFixture",
                                                        "weatherSpawnFixtureOmitted"};
        for (auto name : NAMES)
            ASSERT_TRUE(pool.insert(1.0, String(name)));
        List<Vec2I> queries;
        (*server)->setup(std::move(pool), 22, WorldGeometry(32, 64),
                         [&](Vec2I const& tile) -> std::expected<bool, StarException> {
                             queries.push_back(tile);
                             return spawn_effects_active(tile);
                         });

        struct Section {
            int left;
            int right;
            int top;
        };
        constexpr Section BARE[] = {{0, 2, 20},   {2, 4, 27},  {4, 6, 27},   {6, 8, 27},
                                    {8, 9, 27},   {9, 11, 23}, {11, 13, 23}, {23, 26, 24},
                                    {26, 28, 24}, {28, 32, 20}};
        constexpr Section PADDED[] = {{0, 1, 20},   {1, 5, 27},   {5, 7, 27},
                                      {7, 10, 27},  {10, 12, 23}, {12, 14, 23},
                                      {22, 25, 24}, {25, 29, 24}, {29, 32, 20}};
        // The higher point at x=6 displaces [6,8], x=18 contributes a
        // zero-width rounding draw in a gap, and x=30 splits a higher region.
        constexpr Section BARE_WITH_POINTS[] = {{0, 2, 20},   {2, 4, 27},   {4, 6, 27},
                                                {6, 6, 36},   {8, 9, 27},   {9, 11, 23},
                                                {11, 13, 23}, {18, 18, 32}, {23, 26, 24},
                                                {26, 28, 24}, {28, 30, 20}, {30, 32, 20}};
        constexpr Section PADDED_WITH_POINTS[] = {{0, 1, 20},   {1, 5, 27},   {5, 7, 36},
                                                  {7, 10, 27},  {10, 12, 23}, {12, 14, 23},
                                                  {17, 19, 32}, {22, 25, 24}, {25, 29, 24},
                                                  {29, 31, 20}, {31, 32, 20}};

        List<RectI> regions{{26, 8, 36, 20},
                            {2, 4, 9, 27},
                            {6, 6, 13, 23},
                            {8, 10, 11, 16},
                            {23, 9, 28, 24}};
        constexpr std::uint64_t SEED = 0x83d38f91;
        constexpr float DT = 0.5f;
        const float wind = RandomSource(SEED).next_bool() ? 2.0f : -2.0f;
        for (bool points : {false, true}) {
            SCOPED_TRACE(points);
            if (points)
                regions.append_range(
                    std::array{RectI(6, 8, 6, 36), RectI(18, 8, 18, 32), RectI(30, 8, 30, 16)});
            (*server)->set_client_visible_regions(regions);
            RandomSource expectedRandom(SEED);
            List<Vec2I> expectedQueries;
            List<std::pair<Vec2F, Vec2F>> expected;
            std::size_t effectRejects = 0;
            std::size_t visibleRejects = 0;
            auto collect = [&](std::span<Section const> sections, float rate, int above,
                               Vec2F const& velocity) {
                for (auto const& [left, right, top] : sections) {
                    RectF zone(left, top, right, top + above);
                    auto count = spawn_fixture_count(expectedRandom, rate * zone.width() * DT);
                    for (int i = 0; i < count; ++i) {
                        auto position = spawn_fixture_position(expectedRandom, zone);
                        if (position[1] <= 22)
                            continue;
                        auto tile = Vec2I::floor(position);
                        expectedQueries.push_back(tile);
                        if (!spawn_effects_active(tile)) {
                            ++effectRejects;
                            continue;
                        }
                        if (std::ranges::any_of(regions, [&](RectI const& region) {
                                return RectF(region).contains(position);
                            })) {
                            ++visibleRejects;
                            continue;
                        }
                        expected.emplace_back(position, velocity);
                    }
                }
            };
            auto bare = points ? std::span<Section const>(BARE_WITH_POINTS)
                               : std::span<Section const>(BARE);
            auto padded = points ? std::span<Section const>(PADDED_WITH_POINTS)
                                 : std::span<Section const>(PADDED);
            collect(bare, 2.25f, 6, {2 + wind * 0.5f, -3});
            collect(bare, 3.25f, 0, {wind, -5});
            collect(padded, 1.75f, 6, {4, -2});
            ASSERT_FALSE(expected.empty());
            EXPECT_GT(effectRejects, 0u);
            EXPECT_GT(visibleRejects, 0u);

            auto nextRandom = expectedRandom.next_u64();
            for (auto name : NAMES) {
                SCOPED_TRACE(name);
                (*root)->random().seed(SEED);
                ASSERT_TRUE((*server)->set_weather(name, true));
                ASSERT_EQ((*server)->wind(), wind);
                (*root)->random().seed(SEED);
                queries.clear();
                auto spawned = (*server)->update(DT);
                ASSERT_TRUE(spawned) << spawned.error().what();
                auto actual = (*server)->pull_new_projectiles();
                EXPECT_EQ(queries, expectedQueries);
                ASSERT_EQ(actual.size(), expected.size());
                for (std::size_t i = 0; i < actual.size(); ++i) {
                    EXPECT_FLOAT_EQ(actual[i]->position()[0], expected[i].first[0]) << i;
                    EXPECT_FLOAT_EQ(actual[i]->position()[1], expected[i].first[1]) << i;
                    EXPECT_EQ(actual[i]->velocity(), expected[i].second) << i;
                    EXPECT_EQ(actual[i]->get_team(), EntityDamageTeam(TeamType::Environment)) << i;
                }
                EXPECT_EQ((*root)->random().next_u64(), nextRandom);
            }
        }
    });

const GameTestRegistration WEATHER_PARTICLE_WRAPPED_SWEEP(
    "WeatherTest", "ParticleSpawnPreservesWrappedSweptViewport", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = weather_spawn_fixture_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        WorldGeometry geometry(32, 64);
        auto server = ServerWeather::create(**root);
        ASSERT_TRUE(server) << server.error().what();
        WeatherPool pool;
        ASSERT_TRUE(pool.insert(1.0, String("weatherSpawnFixture")));
        (*server)->setup(std::move(pool), 20, geometry, {});
        ASSERT_TRUE((*server)->set_weather("weatherSpawnFixture", true));
        auto update = (*server)->write_update(0);
        ASSERT_TRUE(update) << update.error().what();

        auto client = ClientWeather::create(**root);
        ASSERT_TRUE(client) << client.error().what();
        List<Vec2I> queries;
        (*client)->setup(geometry, [&](Vec2I const& tile) -> std::expected<bool, StarException> {
            queries.push_back(tile);
            return spawn_effects_active(tile);
        });
        ASSERT_TRUE((*client)->read_update(update->first, {}));
        float wind = (*server)->wind();
        ASSERT_EQ(std::abs(wind), 2.0f);
        constexpr std::uint64_t SEED = 0x64528b21;
        constexpr float DT = 0.5f;
        (*root)->random().seed(SEED);
        RandomSource expectedRandom(SEED);
        for (bool moved : {false, true}) {
            SCOPED_TRACE(moved);
            RectI viewport = moved ? RectI(-4, 19, 4, 27) : RectI(26, 18, 34, 26);
            List<Vec2I> expectedQueries;
            struct Sample {
                Vec2F position;
                Vec2F velocity;
                Vec2F finalVelocity;
                float rotation;
                std::string_view text;
            };
            List<Sample> expected;
            std::size_t undergroundRejects = 0;
            std::size_t effectRejects = 0;
            auto collect = [&](std::initializer_list<RectF> zones, float density, Vec2F base,
                               Vec2F baseVelocity, float rotation, bool rotates,
                               std::string_view text) {
                Vec2F velocity = baseVelocity + Vec2F(wind, 0);
                if (rotates)
                    rotation += Vec2F::angle_between_2(Vec2F(0, 1), velocity);
                for (auto const& zone : zones) {
                    // Zero-width strips are not emitted by rectangle subtraction.
                    if (zone.width() == 0)
                        continue;
                    auto count =
                        spawn_fixture_count(expectedRandom, density * zone.width() * zone.height());
                    for (int i = 0; i < count; ++i) {
                        auto point = spawn_fixture_position(expectedRandom, zone);
                        if (point[1] <= 20) {
                            ++undergroundRejects;
                            continue;
                        }
                        auto position = base + geometry.xwrap(point);
                        auto tile = Vec2I::floor(position);
                        expectedQueries.push_back(tile);
                        if (spawn_effects_active(tile))
                            expected.emplace_back(position, velocity, baseVelocity, rotation, text);
                        else
                            ++effectRejects;
                    }
                }
            };
            auto rotatingZones = [&](std::initializer_list<RectF> zones) {
                collect(zones, 0.875f, {1.25f, 3.5f}, {6, 4}, std::numbers::pi_v<float> / 12, true,
                        "a rotating weather particle");
            };
            auto fixedZones = [&](std::initializer_list<RectF> zones) {
                collect(zones, 0.625f, {-0.75f, 4.25f}, {-2, -2}, std::numbers::pi_v<float> / 6,
                        false, "a stationary rotation particle");
            };
            if (moved) {
                // After aligning across the seam the prior frame was [-6,2]×[18,26].
                // The two velocities uncover different strips in a defined order.
                float rotatingLeft = -3 + wind * DT;
                float fixedRight = 1 + wind * DT;
                rotatingZones({{-4, 19, rotatingLeft, 27}, {rotatingLeft, 19, 4, 20}});
                fixedZones({{fixedRight, 19, 4, 27}, {-4, 25, fixedRight, 27}});
            } else {
                rotatingZones({RectF(viewport)});
                fixedZones({RectF(viewport)});
            }
            ASSERT_FALSE(expected.empty());
            EXPECT_GT(undergroundRejects, 0u);
            EXPECT_GT(effectRejects, 0u);

            queries.clear();
            (*client)->set_visible_region(viewport);
            auto spawned = (*client)->update(DT);
            ASSERT_TRUE(spawned) << spawned.error().what();
            auto actual = (*client)->pull_new_particles();
            EXPECT_EQ(queries, expectedQueries);
            ASSERT_EQ(actual.size(), expected.size());
            for (std::size_t i = 0; i < actual.size(); ++i) {
                EXPECT_FLOAT_EQ(actual[i].position[0], expected[i].position[0]) << i;
                EXPECT_FLOAT_EQ(actual[i].position[1], expected[i].position[1]) << i;
                EXPECT_EQ(actual[i].velocity, expected[i].velocity) << i;
                EXPECT_EQ(actual[i].finalVelocity, expected[i].finalVelocity) << i;
                EXPECT_FLOAT_EQ(actual[i].rotation, expected[i].rotation) << i;
                EXPECT_EQ(actual[i].string.utf8(), expected[i].text) << i;
            }
            EXPECT_EQ((*root)->random().next_u64(), expectedRandom.next_u64());
        }
    });
