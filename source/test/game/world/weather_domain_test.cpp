import star.json;
import star.string;
import star.ordered_map;
import star.thread;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.color;
import star.bi_map;
import star.game_types;
import star.random;
import star.rect;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.lru_cache;
import star.perlin;
import star.id_map;
import star.set;
import star.casting;
import star.strong_typedef;

import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_damage;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.celestial_types;
import star.world_template;
import star.game_test;
import star.ambient;
import star.biome;
import star.algorithm;
import star.byte_array;
import star.file;
import star.net_packets;
import star.sky;
import star.time;
import star.vector;
import star.warping;
import star.world_server;

#include "gtest/gtest.h"

import star.biome_database;
import star.weather;

using namespace Star;

namespace {

[[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
make_garden_world(Root& root, std::shared_ptr<::Star::TerrestrialWorldParameters> parameters,
                  std::uint64_t seed) {
    return WorldTemplate::create(root, std::move(parameters), SkyParameters(), seed);
}

[[nodiscard]] static std::expected<
    std::optional<std::reference_wrapper<WorldTemplate::WeatherLayer const>>, StarException>
layer_at(WorldTemplate const& world, int height) {
    return world.weather_layer_at({0, height});
}

[[nodiscard]] static std::expected<std::unique_ptr<Root>, StarException>
weather_transition_root(GameTest& fixture, String const& directory) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto made = File::create_directory(overlay); !made)
        return std::unexpected(std::move(made.error()));
    for (
        auto const& [name, contents] : std::initializer_list<std::pair<String, String>>{
            {"preload.config", "[]"},
            {"weather.config", R"({"weatherWarmupTime":4,"weatherCooldownTime":4})"},
            {"transition-a.weather",
             R"({"name":"transition-a","duration":[20,20],"maximumWind":4,"statusEffects":["a"]})"},
            {"transition-b.weather",
             R"({"name":"transition-b","duration":[28,32],"maximumWind":8,"statusEffects":["b"]})"},
            {"transition-invalid.weather",
             R"({"name":"transition-invalid","duration":[20,10],"maximumWind":16,"statusEffects":["invalid"]})"}}) {
        auto written = File::write_file(contents, File::relative_to(overlay, name));
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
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

void expect_active_weather(ServerWeather const& weather, std::optional<String> expected) {
    auto active = weather.active_weather();
    ASSERT_TRUE(active) << active.error().what();
    EXPECT_EQ(*active, expected);
}

}  // namespace

const GameTestRegistration WEATHER_REGION_CHANGES(
    "WeatherDomainTest", "ProjectileSectionsFollowCallbacksAndGeometryChanges",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        String config(R"({
            "name":"regionChanges", "duration":[10,10],
            "projectiles":[
                {"projectile":"grenade","velocity":[0,-1],"ratePerX":1,
                 "spawnAboveRegion":0,"spawnHorizontalPad":0},
                {"projectile":"grenade","velocity":[0,-2],"ratePerX":1,
                 "spawnAboveRegion":0,"spawnHorizontalPad":0}
            ]
        })");
        ASSERT_TRUE(File::write_file(config, File::relative_to(overlay, "regionChanges.weather")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.mixRandomEntropy = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto server = ServerWeather::create(**root);
        ASSERT_TRUE(server);
        auto& weather = **server;
        WeatherPool pool;
        ASSERT_TRUE(pool.insert(1.0, "regionChanges"));
        List<Vec2I> queries;
        RectI const moved(32, 0, 34, 9);
        auto query = [&](Vec2I tile) -> std::expected<bool, StarException> {
            queries.push_back(tile);
            if (queries.size() == 1)
                weather.set_client_visible_regions({moved});
            return false;
        };
        weather.setup(pool, 0, WorldGeometry(64, 64), query);
        ASSERT_TRUE(weather.set_weather("regionChanges", true));
        weather.set_client_visible_regions({RectI(4, 0, 6, 7)});
        ASSERT_TRUE(weather.update(1.0));
        ASSERT_EQ(queries.size(), 4u);
        // The first callback moves the window. Finish this section at the
        // original height and rebuild for the second config with the same pad.
        for (std::size_t i = 0; i < queries.size(); ++i)
            EXPECT_EQ(queries[i][1], i < 2 ? 7 : 9);

        weather.set_client_visible_regions({moved});
        ASSERT_TRUE(weather.update(1.0));
        ASSERT_EQ(queries.size(), 8u);
        for (std::size_t i = 4; i < 8; ++i)
            EXPECT_GE(queries[i][0], 32);

        weather.setup(pool, 0, WorldGeometry(32, 64), query);
        ASSERT_TRUE(weather.set_weather("regionChanges", true));
        weather.set_client_visible_regions({moved});
        ASSERT_TRUE(weather.update(1.0));
        ASSERT_EQ(queries.size(), 12u);
        for (std::size_t i = 8; i < 12; ++i)
            EXPECT_LT(queries[i][0], 3);
    });

const GameTestRegistration WEATHER_FORCE_RESCHEDULE(
    "WeatherDomainTest", "UnforceSchedulesCurrentWeather", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = weather_transition_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto server = ServerWeather::create(**root);
        ASSERT_TRUE(server) << server.error().what();
        auto& weather = **server;

        WeatherPool pool;
        ASSERT_TRUE(pool.insert(1.0, "transition-a"));
        ASSERT_TRUE(pool.insert(1.0e9, "transition-b"));
        WorldGeometry const geometry(Vec2U(128, 128));
        weather.setup(pool, 0, geometry, {});
        ASSERT_TRUE(weather.set_weather("transition-a", false));
        ASSERT_TRUE(weather.force_weather(true));
        ASSERT_TRUE(weather.update(40.0));
        auto initialWind = weather.wind();
        ASSERT_FLOAT_EQ(std::abs(initialWind), 4.0f);

        constexpr std::uint64_t SEED = 971;
        (*root)->random().seed(SEED);
        RandomSource draws(SEED);
        ASSERT_TRUE(draws.uniform_double(20.0, 20.0));
        ASSERT_EQ(pool.select_index(draws), 1u);
        ASSERT_TRUE(draws.uniform_double(28.0, 32.0));
        (void)draws.next_bool();

        ASSERT_TRUE(weather.force_weather(false));
        ASSERT_TRUE(weather.update(0.0));
        expect_active_weather(weather, String("transition-a"));
        EXPECT_FLOAT_EQ(weather.wind(), initialWind);
        ASSERT_TRUE(weather.update(18.0));
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 0.5f);
        ASSERT_TRUE(weather.force_weather(false));  // Do not resample or extend the deadline.
        ASSERT_TRUE(weather.update(2.0));
        expect_active_weather(weather, String("transition-b"));
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 0.0f);
        ASSERT_TRUE(weather.update(1.0));
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 0.25f);
        EXPECT_EQ((*root)->random().next_u64(), draws.next_u64());

        ASSERT_TRUE(weather.set_weather_index(pool.size(), true));
        ASSERT_TRUE(weather.update(40.0));
        expect_active_weather(weather, {});
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 0.0f);
        ASSERT_TRUE(weather.force_weather(false));
        ASSERT_TRUE(weather.update(0.0));  // A cleared slot has no weather to schedule.
        auto active = weather.active_weather();
        ASSERT_TRUE(active && *active);

        ASSERT_TRUE(weather.set_weather("transition-a", true));
        weather.setup({}, 0, geometry, {});
        expect_active_weather(weather, {});
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 0.0f);
        EXPECT_FLOAT_EQ(weather.wind(), 0.0f);
        weather.setup(std::move(pool), 0, geometry, {});
        ASSERT_TRUE(weather.update(4.0));
        active = weather.active_weather();
        ASSERT_TRUE(active && *active);
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 1.0f);
    });

const GameTestRegistration WEATHER_FAILED_TRANSITION(
    "WeatherDomainTest", "FailedWeatherTransitionsKeepActiveState", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = weather_transition_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto server = ServerWeather::create(**root);
        ASSERT_TRUE(server) << server.error().what();
        auto& weather = **server;

        WeatherPool pool;
        ASSERT_TRUE(pool.insert(1.0, "transition-a"));
        ASSERT_TRUE(pool.insert(1.0, "transition-missing"));
        ASSERT_TRUE(pool.insert(1.0e9, "transition-invalid"));
        weather.setup(pool, 0, WorldGeometry(Vec2U(128, 128)), {});
        ASSERT_TRUE(weather.set_weather_index(0, true));
        auto initialWind = weather.wind();
        EXPECT_FALSE(weather.set_weather_index(1, false));  // Failed lookup.
        expect_active_weather(weather, String("transition-a"));
        EXPECT_FALSE(weather.set_weather_index(2, false));  // Failed duration after lookup.
        ASSERT_TRUE(weather.update(40.0));  // Both failures must retain forced mode.
        expect_active_weather(weather, String("transition-a"));
        EXPECT_EQ(weather.status_effects(), StringList{"a"});
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 1.0f);
        EXPECT_FLOAT_EQ(weather.wind(), initialWind);

        ASSERT_TRUE(weather.force_weather(false));
        constexpr std::uint64_t SEED = 971;
        (*root)->random().seed(SEED);
        RandomSource draws(SEED);
        ASSERT_EQ(pool.select_index(draws), 2u);
        EXPECT_FALSE(weather.update(20.0));  // Failed automatic selection at the deadline.
        expect_active_weather(weather, String("transition-a"));
        EXPECT_EQ(weather.status_effects(), StringList{"a"});
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 1.0f);
        EXPECT_FLOAT_EQ(weather.wind(), initialWind);
        EXPECT_EQ((*root)->random().next_u64(), draws.next_u64());

        ASSERT_TRUE(weather.set_weather_index(2, true));  // Forcing does not sample a duration.
        EXPECT_FALSE(weather.force_weather(false));
        ASSERT_TRUE(weather.update(40.0));  // A failed unforce also leaves forcing intact.
        expect_active_weather(weather, String("transition-invalid"));
        EXPECT_EQ(weather.status_effects(), StringList{"invalid"});
    });

const GameTestRegistration WEATHER_TRANSITION_DRAW_ORDER(
    "WeatherDomainTest", "ManualAndAutomaticWeatherKeepDrawOrder", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = weather_transition_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto server = ServerWeather::create(**root);
        ASSERT_TRUE(server) << server.error().what();
        auto& weather = **server;
        WeatherPool pool;
        ASSERT_TRUE(pool.insert(1.0, "transition-b"));
        weather.setup(pool, 0, WorldGeometry(Vec2U(128, 128)), {});
        ASSERT_TRUE((*root)->content().get<BiomeDatabase>());

        constexpr std::uint64_t SEED = 971;
        (*root)->random().seed(SEED);
        RandomSource draws(SEED);
        float manualWind = draws.next_bool() ? 8.0f : -8.0f;
        auto manualDuration = draws.uniform_double(28.0, 32.0);
        ASSERT_TRUE(manualDuration);
        ASSERT_EQ(pool.select_index(draws), 0u);
        auto autoDuration = draws.uniform_double(28.0, 32.0);
        ASSERT_TRUE(autoDuration);
        float autoWind = draws.next_bool() ? 8.0f : -8.0f;

        ASSERT_TRUE(weather.set_weather_index(0, false));
        EXPECT_FLOAT_EQ(weather.wind(), manualWind);
        ASSERT_TRUE(weather.update(*manualDuration - 2.0));
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 0.5f);
        ASSERT_TRUE(weather.update(3.0));  // Warm up from the previous deadline, not this tick.
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 0.25f);
        EXPECT_FLOAT_EQ(weather.wind(), autoWind * 0.25f);
        ASSERT_TRUE(
            weather.update(*autoDuration - 3.0));  // Cool down from the newly scheduled time.
        EXPECT_FLOAT_EQ(weather.weather_intensity(), 0.75f);
        EXPECT_EQ((*root)->random().next_u64(), draws.next_u64());
    });

const GameTestRegistration WEATHER_DOMAIN_DEFAULT_TERRESTRIAL_OWNERSHIP(
    "WeatherDomainTest", "DefaultTerrestrialOwnership", [](GameTest& fixture) {
        std::uint64_t seed = 1234;
        auto parameters =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", seed);
        ASSERT_TRUE(parameters);
        auto world = make_garden_world(fixture.root(), *parameters, seed);
        ASSERT_TRUE(world);

        auto surface = layer_at(**world, (*parameters)->surfaceLayer.layerMinHeight);
        auto atmosphere = layer_at(**world, (*parameters)->atmosphereLayer.layerMinHeight);
        auto subsurface = layer_at(**world, (*parameters)->subsurfaceLayer.layerMinHeight);
        auto space = layer_at(**world, (*parameters)->spaceLayer.layerMinHeight);
        auto core = layer_at(**world, (*parameters)->coreLayer.layerMinHeight);

        ASSERT_TRUE(surface);
        ASSERT_TRUE(atmosphere);
        ASSERT_TRUE(subsurface);
        ASSERT_TRUE(space);
        ASSERT_TRUE(core);
        ASSERT_TRUE(*surface);
        ASSERT_TRUE(*atmosphere);
        ASSERT_TRUE(*subsurface);
        ASSERT_TRUE(*space);
        ASSERT_TRUE(*core);
        EXPECT_EQ((*surface)->get().domain, std::optional<String>(String("surface")));
        EXPECT_EQ((*atmosphere)->get().domain, (*surface)->get().domain);
        EXPECT_EQ((*subsurface)->get().domain, (*surface)->get().domain);
        EXPECT_FALSE((*space)->get().domain);
        EXPECT_FALSE((*core)->get().domain);

        for (auto const& underground : (*parameters)->undergroundLayers) {
            auto layer = layer_at(**world, underground.layerMinHeight);
            ASSERT_TRUE(layer);
            ASSERT_TRUE(*layer);
            EXPECT_FALSE((*layer)->get().domain);
        }

        auto surfaceDomain = (*world)->weather_domain("surface");
        ASSERT_TRUE(surfaceDomain);
        ASSERT_TRUE(*surfaceDomain);
        EXPECT_EQ((*surfaceDomain)->get().effectsMinHeight,
                  (*parameters)->subsurfaceLayer.layerMinHeight);
    });

const GameTestRegistration WEATHER_DOMAIN_EXPLICIT_LAYER_WEATHER_CREATES_INDEPENDENT_DOMAIN(
    "WeatherDomainTest", "ExplicitLayerWeatherCreatesIndependentDomain", [](GameTest& fixture) {
        std::uint64_t seed = 5678;
        auto parameters =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", seed);
        ASSERT_TRUE(parameters);
        (*parameters)->atmosphereLayer.primaryRegion.biome = "garden";
        auto world = make_garden_world(fixture.root(), *parameters, seed);
        ASSERT_TRUE(world);

        auto atmosphere = layer_at(**world, (*parameters)->atmosphereLayer.layerMinHeight);
        ASSERT_TRUE(atmosphere);
        ASSERT_TRUE(*atmosphere);
        EXPECT_EQ((*atmosphere)->get().domain, std::optional<String>(String("atmosphere")));

        auto atmosphereDomain = (*world)->weather_domain("atmosphere");
        ASSERT_TRUE(atmosphereDomain);
        ASSERT_TRUE(*atmosphereDomain);
        EXPECT_FALSE((*atmosphereDomain)->get().pool.empty());
        EXPECT_EQ((*atmosphereDomain)->get().effectsMinHeight,
                  (*parameters)->atmosphereLayer.layerMinHeight);
    });

const GameTestRegistration WEATHER_DOMAIN_WEATHER_PROPERTY_PRESENCE_IS_DISTINCT_FROM_OMISSION(
    "WeatherDomainTest", "WeatherPropertyPresenceIsDistinctFromOmission", [](GameTest& fixture) {
        auto biomes = fixture.root().content().get<BiomeDatabase>();
        ASSERT_TRUE(biomes);
        auto garden = (*biomes)->biome_has_weather("garden");
        ASSERT_TRUE(garden);
        EXPECT_TRUE(*garden);
        auto atmosphere = (*biomes)->biome_has_weather("atmosphere");
        ASSERT_TRUE(atmosphere);
        EXPECT_FALSE(*atmosphere);
    });

const GameTestRegistration FLOATING_TRACK_OVERRIDES(
    "AmbientTest", "FloatingOverridesFollowWorldParameters", [](GameTest& fixture) {
        std::uint64_t seed = 1234;
        auto garden =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", seed);
        ASSERT_TRUE(garden);
        auto world = make_garden_world(fixture.root(), *garden, seed);
        ASSERT_TRUE(world);
        int y = (*garden)->surfaceLayer.layerBaseHeight;
        auto biome = (*world)->environment_biome(0, y);
        ASSERT_TRUE(biome && *biome);

        auto floating = std::make_shared<FloatingDungeonWorldParameters>();
        floating->dayAmbientNoises = "/sfx/day.ogg";
        floating->nightMusicTrack = "/music/night.ogg";
        ASSERT_TRUE((*world)->set_world_parameters(std::move(floating)));
        auto ambient = (*world)->ambient_noises(0, y);
        auto music = (*world)->music_track(0, y);
        ASSERT_TRUE(ambient && *ambient);
        ASSERT_TRUE(music && *music);
        EXPECT_EQ((*ambient)->daySounds.tracks, StringList{"/sfx/day.ogg"});
        EXPECT_TRUE((*ambient)->nightSounds.tracks.empty());
        EXPECT_TRUE((*music)->daySounds.tracks.empty());
        EXPECT_EQ((*music)->nightSounds.tracks, StringList{"/music/night.ogg"});
        auto otherAmbient = (*world)->ambient_noises(1, 0);
        auto otherMusic = (*world)->music_track(1, 0);
        ASSERT_TRUE(otherAmbient);
        ASSERT_TRUE(otherMusic);
        EXPECT_EQ(*otherAmbient, *ambient);
        EXPECT_EQ(*otherMusic, *music);

        auto replacement = std::make_shared<FloatingDungeonWorldParameters>();
        replacement->nightAmbientNoises = "/sfx/night.ogg";
        ASSERT_TRUE((*world)->set_world_parameters(std::move(replacement)));
        auto nextAmbient = (*world)->ambient_noises(0, y);
        ASSERT_TRUE(nextAmbient && *nextAmbient);
        EXPECT_NE(*nextAmbient, *ambient);
        EXPECT_TRUE((*nextAmbient)->daySounds.tracks.empty());
        EXPECT_EQ((*nextAmbient)->nightSounds.tracks, StringList{"/sfx/night.ogg"});
        auto biomeMusic = (*world)->music_track(0, y);
        ASSERT_TRUE(biomeMusic);
        EXPECT_EQ(*biomeMusic, (*biome)->musicTrack);

        ASSERT_TRUE((*world)->set_world_parameters(*garden));
        auto biomeAmbient = (*world)->ambient_noises(0, y);
        ASSERT_TRUE(biomeAmbient);
        EXPECT_EQ(*biomeAmbient, (*biome)->ambientNoises);
    });

const GameTestRegistration TERRESTRIAL_LAYER_REQUIRES_SUBREGIONS(
    "WorldParameters", "LayoutRejectsMissingNativeSubregion", [](GameTest& fixture) {
        constexpr std::uint64_t SEED = 1234;
        auto source =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", SEED);
        ASSERT_TRUE(source) << source.error().what();
        // Native callers can construct layers without passing through either decoder.
        auto& layer = (*source)->coreLayer;
        layer.secondarySubRegions.clear();
        layer.secondaryRegions.push_back(layer.primaryRegion);
        auto layout = WorldLayout::build_terrestrial_layout(fixture.root(), **source, SEED);
        EXPECT_FALSE(layout);
    });

const GameTestRegistration INVALID_WEATHER_REPLACEMENT(
    "WeatherDomainTest", "InvalidReplacementPreservesTemplateWeather", [](GameTest& fixture) {
        constexpr std::uint64_t SEED = 1234;
        auto parameters =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", SEED);
        if (!fixture.check(bool(parameters),
                           parameters ? "generate garden parameters" : parameters.error().what()))
            return;
        auto world = make_garden_world(fixture.root(), *parameters, SEED);
        if (!fixture.check(bool(world), world ? "create garden template" : world.error().what()))
            return;

        auto replacement = std::make_shared<TerrestrialWorldParameters>(**parameters);
        auto const height = replacement->atmosphereLayer.layerMinHeight;
        replacement->atmosphereLayer.primaryRegion.biome = "garden";
        replacement->spaceLayer.primaryRegion.biome = "unknown-terraform-test-biome";
        auto rejected = (*world)->set_world_parameters(replacement);
        if (!fixture.check(!rejected, "reject parameters with an unknown biome in the space layer"))
            return;
        fixture.check((*world)->world_parameters() == *parameters,
                      "keep the original world parameters");
        fixture.check((*world)->weather_domains().size() == 1,
                      "keep the single existing weather domain");
        auto layer = layer_at(**world, height);
        if (!fixture.check(layer && *layer, "find the existing atmosphere layer"))
            return;
        fixture.check((*layer)->get().domain == std::optional<String>("surface"),
                      "atmosphere still inherits surface weather");

        replacement->spaceLayer.primaryRegion.biome = (*parameters)->spaceLayer.primaryRegion.biome;
        auto applied = (*world)->set_world_parameters(replacement);
        if (!fixture.check(bool(applied),
                           applied ? "apply the repaired parameters" : applied.error().what()))
            return;
        fixture.check((*world)->world_parameters() == replacement,
                      "publish the repaired parameters");
        auto newLayer = layer_at(**world, height);
        if (!fixture.check(newLayer && *newLayer, "find the repaired atmosphere layer"))
            return;
        fixture.check((*newLayer)->get().domain == std::optional<String>("atmosphere"),
                      "atmosphere now has its own weather domain");
        auto domain = (*world)->weather_domain("atmosphere");
        if (!fixture.check(domain && *domain, "find the new atmosphere weather domain"))
            return;
        fixture.check((*domain)->get().effectsMinHeight == height,
                      "effects begin at the atmosphere layer boundary");
        fixture.check(!(*domain)->get().pool.empty(), "populate the atmosphere weather pool");
    });

const GameTestRegistration TERRAFORM_RETRY(
    "WeatherDomainTest", "TerraformFailureKeepsLiveWorldUntilRetry", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create isolated terraform directory"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)),
                          "remove isolated terraform directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create the test asset overlay"))
            return;
        auto patch = File::relative_to(overlay, "sky.config.patch");
        if (!fixture.check(bool(File::write_file(String("[]"), patch)),
                           "install a valid sky config patch"))
            return;

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.mixRandomEntropy = false;
        auto isolated = Root::create(std::move(settings));
        if (!fixture.check(bool(isolated),
                           isolated ? "create isolated game root" : isolated.error().what()))
            return;
        auto& root = **isolated;
        auto assets = root.assets();
        if (!fixture.check(bool(assets),
                           assets ? "load isolated game assets" : assets.error().what()))
            return;

        constexpr std::uint64_t SEED = 1234;
        auto parameters = generate_terrestrial_world_parameters(root, "garden", "small", SEED);
        if (!fixture.check(bool(parameters),
                           parameters ? "generate garden parameters" : parameters.error().what()))
            return;
        (*parameters)->atmosphereLayer.primaryRegion.biome = "garden";
        SkyParameters initialSky(SkyParameters{}, *parameters);
        initialSky.seed = SEED;
        auto worldTemplate = WorldTemplate::create(root, *parameters, initialSky, SEED);
        if (!fixture.check(bool(worldTemplate), worldTemplate ? "create terrestrial template"
                                                              : worldTemplate.error().what()))
            return;
        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(bool(storage),
                           storage ? "create ephemeral world storage" : storage.error().what()))
            return;
        auto world = WorldServer::create(root, *worldTemplate, std::move(*storage));
        if (!fixture.check(bool(world), world ? "create the live world" : world.error().what()))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*world)->close()), "close the live world"); });

        auto clock = std::make_shared<Clock>(false);
        clock->set_time(345.0);
        (*world)->set_reference_clock(clock);
        auto oldSky = (*world)->sky();
        auto before = (*worldTemplate)->store();
        if (!fixture.check(bool(before),
                           before ? "store the initial world template" : before.error().what()))
            return;

        Vec2F surface(500, (*parameters)->surfaceLayer.layerMinHeight);
        Vec2F atmosphere(500, (*parameters)->atmosphereLayer.layerMinHeight);
        auto surfaceWeather = (*world)->weather_list(surface);
        auto atmosphereWeather = (*world)->weather_list(atmosphere);
        if (!fixture.check(surfaceWeather && !surfaceWeather->empty(),
                           "surface has a weather pool") ||
            !fixture.check(atmosphereWeather && !atmosphereWeather->empty(),
                           "atmosphere has a weather pool") ||
            !fixture.check(bool((*world)->set_weather(surface, surfaceWeather->front(), true)),
                           "force surface weather") ||
            !fixture.check(bool(
                               (*world)->set_weather(atmosphere, atmosphereWeather->front(), true)),
                           "force atmosphere weather"))
            return;

        std::array<ConnectionId, 2> const clients{MIN_CLIENT_CONNECTION_ID,
                                                  MIN_CLIENT_CONNECTION_ID + 1};
        for (auto client : clients) {
            auto added = (*world)->add_client(client, SpawnTargetPosition(surface), true);
            if (!fixture.check(added && *added, "join the live world at the surface"))
                return;
        }

        String const target("desert");
        if (!fixture.check(bool(File::write_file(
                               String(R"([{"op":"replace","path":"/stars/frames","value":-1}])"),
                               patch)),
                           "invalidate the sky star frame count"))
            return;
        if (!fixture.check(bool(root.hot_reload()), "publish changed sky settings"))
            return;
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto rejected = (*world)->set_planet_type(target, target);
            if (!fixture.check(!rejected, "reject terraforming while sky settings are invalid"))
                return;
            fixture.check(rejected.error().is<SkyException>(), rejected.error().what());
        }
        fixture.check((*world)->sky() == oldSky, "retain the active sky after failure");
        fixture.check((*world)->sky()->reference_clock() == clock,
                      "retain the active sky clock after failure");
        fixture.check((*world)->epoch_time() == 345.0, "retain the active sky time after failure");
        fixture.check((*worldTemplate)->world_parameters() == *parameters,
                      "retain the active template parameters after failure");
        auto afterFailure = (*worldTemplate)->store();
        if (!fixture.check(bool(afterFailure), afterFailure ? "store the template after failure"
                                                            : afterFailure.error().what()))
            return;
        fixture.check(*afterFailure == *before,
                      "keep saved world and sky parameters unchanged after failure");
        fixture.check(!(*world)->pull_new_planet_type(),
                      "do not notify the universe of a rejected planet type");
        auto surfaceAfterFailure = (*world)->active_weather(surface);
        auto atmosphereAfterFailure = (*world)->active_weather(atmosphere);
        if (!fixture.check(surfaceAfterFailure && atmosphereAfterFailure,
                           "read active weather after failure"))
            return;
        fixture.check(*surfaceAfterFailure == std::optional<String>(surfaceWeather->front()),
                      "retain active surface weather after failure");
        fixture.check(*atmosphereAfterFailure == std::optional<String>(atmosphereWeather->front()),
                      "retain active atmosphere weather after failure");
        for (auto client : clients) {
            auto packets = (*world)->get_outgoing_packets(client);
            if (!fixture.check(bool(packets),
                               packets ? "drain packets after failure" : packets.error().what()) ||
                !fixture.check(packets->size() == 2, "failure does not queue any new packets"))
                return;
            fixture.check((*packets)[0]->type() == PacketType::WorldStart,
                          "retain the pending world start packet");
            fixture.check((*packets)[1]->type() == PacketType::CentralStructureUpdate,
                          "retain the pending central structure update");
        }

        if (!fixture.check(bool(File::write_file(String("[]"), patch)),
                           "repair the sky config patch"))
            return;
        if (!fixture.check(bool(root.hot_reload()), "publish changed sky settings"))
            return;
        auto applied = (*world)->set_planet_type(target, target);
        if (!fixture.check(bool(applied), applied ? "retry the same terraforming request"
                                                  : applied.error().what()))
            return;
        auto committed = as<TerrestrialWorldParameters>((*worldTemplate)->world_parameters());
        if (!fixture.check(bool(committed), "the committed world parameters are terrestrial"))
            return;
        fixture.check(committed->typeName == target, "publish the new planet type");
        fixture.check(committed->primaryBiome == target, "publish the new primary biome");
        fixture.check(committed->terraformed, "mark the world terraformed");
        auto replacementSky = (*world)->sky();
        fixture.check(replacementSky != oldSky, "replace the active sky on success");
        fixture.check(replacementSky->reference_clock() == clock, "carry over the sky clock");
        fixture.check((*world)->epoch_time() == 345.0, "carry over the sky time");
        fixture.check(replacementSky->seed() == (*worldTemplate)->sky_parameters().seed,
                      "active and template sky seeds agree");
        auto afterRetry = (*worldTemplate)->store();
        if (!fixture.check(bool(afterRetry), afterRetry ? "store the template after retry"
                                                        : afterRetry.error().what()))
            return;
        fixture.check(*afterRetry != *before, "save the committed parameters after retry");
        auto surfaceAfterRetry = (*world)->active_weather(surface);
        auto atmosphereAfterRetry = (*world)->active_weather(atmosphere);
        if (!fixture.check(surfaceAfterRetry && atmosphereAfterRetry,
                           "read active weather after retry"))
            return;
        fixture.check(!*surfaceAfterRetry, "replace the old surface weather on commit");
        fixture.check(*atmosphereAfterRetry == std::optional<String>(atmosphereWeather->front()),
                      "keep the independent atmosphere weather on commit");
        fixture.check((*world)->pull_new_planet_type() == std::optional(std::pair(target, target)),
                      "notify the universe of the committed planet type");

        std::shared_ptr<WorldParametersUpdatePacket> sharedPacket;
        for (auto client : clients) {
            auto packets = (*world)->get_outgoing_packets(client);
            if (!fixture.check(bool(packets),
                               packets ? "drain packets after retry" : packets.error().what()) ||
                !fixture.check(packets->size() == 1, "queue one update per client after retry"))
                return;
            auto packet = as<WorldParametersUpdatePacket>((*packets)[0]);
            if (!fixture.check(bool(packet), "the queued packet is a world parameters update"))
                return;
            if (!sharedPacket)
                sharedPacket = std::move(packet);
            else
                fixture.check(packet == sharedPacket, "both clients share the prepared packet");
        }
        auto decoded = net_load_visitable_world_parameters(sharedPacket->parametersData.span());
        if (!fixture.check(bool(decoded), decoded ? "decode the queued world parameters"
                                                  : decoded.error().what()) ||
            !fixture.check(bool(*decoded), "the queued packet contains world parameters"))
            return;
        auto storedPayload = (*decoded)->store();
        auto storedCommitted = committed->store();
        if (!fixture.check(storedPayload && storedCommitted,
                           "store the queued and committed parameters"))
            return;
        fixture.check(*storedPayload == *storedCommitted,
                      "the queued payload matches the committed parameters");

        fixture.check(bool((*world)->set_planet_type(target, target)),
                      "repeating the committed request succeeds");
        fixture.check(!(*world)->pull_new_planet_type(),
                      "repeating the committed request does not notify the universe again");
        for (auto client : clients) {
            auto packets = (*world)->get_outgoing_packets(client);
            if (!fixture.check(bool(packets), packets ? "drain packets after repeating the request"
                                                      : packets.error().what()))
                return;
            fixture.check(packets->empty(),
                          "repeating the committed request does not queue another update");
        }
    });
