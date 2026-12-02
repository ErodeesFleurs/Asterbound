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

using namespace Star;

namespace {

[[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
makeGardenWorld(Root& root, std::shared_ptr<::Star::TerrestrialWorldParameters> parameters,
                std::uint64_t seed) {
    return WorldTemplate::create(root, std::move(parameters), SkyParameters(), seed);
}

[[nodiscard]] static std::expected<
    std::optional<std::reference_wrapper<WorldTemplate::WeatherLayer const>>, StarException>
layerAt(WorldTemplate const& world, int height) {
    return world.weather_layer_at({0, height});
}

}  // namespace

const GameTestRegistration weatherDomainDefaultTerrestrialOwnership(
    "WeatherDomainTest", "DefaultTerrestrialOwnership", [](GameTest& fixture) {
        std::uint64_t seed = 1234;
        auto parameters =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", seed);
        ASSERT_TRUE(parameters);
        auto world = makeGardenWorld(fixture.root(), *parameters, seed);
        ASSERT_TRUE(world);

        auto surface = layerAt(**world, (*parameters)->surfaceLayer.layerMinHeight);
        auto atmosphere = layerAt(**world, (*parameters)->atmosphereLayer.layerMinHeight);
        auto subsurface = layerAt(**world, (*parameters)->subsurfaceLayer.layerMinHeight);
        auto space = layerAt(**world, (*parameters)->spaceLayer.layerMinHeight);
        auto core = layerAt(**world, (*parameters)->coreLayer.layerMinHeight);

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
            auto layer = layerAt(**world, underground.layerMinHeight);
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

const GameTestRegistration weatherDomainExplicitLayerWeatherCreatesIndependentDomain(
    "WeatherDomainTest", "ExplicitLayerWeatherCreatesIndependentDomain", [](GameTest& fixture) {
        std::uint64_t seed = 5678;
        auto parameters =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", seed);
        ASSERT_TRUE(parameters);
        (*parameters)->atmosphereLayer.primaryRegion.biome = "garden";
        auto world = makeGardenWorld(fixture.root(), *parameters, seed);
        ASSERT_TRUE(world);

        auto atmosphere = layerAt(**world, (*parameters)->atmosphereLayer.layerMinHeight);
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

const GameTestRegistration weatherDomainWeatherPropertyPresenceIsDistinctFromOmission(
    "WeatherDomainTest", "WeatherPropertyPresenceIsDistinctFromOmission", [](GameTest& fixture) {
        auto biomes = fixture.root().biome_database();
        ASSERT_TRUE(biomes);
        auto garden = (*biomes)->biome_has_weather("garden");
        ASSERT_TRUE(garden);
        EXPECT_TRUE(*garden);
        auto atmosphere = (*biomes)->biome_has_weather("atmosphere");
        ASSERT_TRUE(atmosphere);
        EXPECT_FALSE(*atmosphere);
    });

const GameTestRegistration floating_track_overrides(
    "AmbientTest", "FloatingOverridesFollowWorldParameters", [](GameTest& fixture) {
        std::uint64_t seed = 1234;
        auto garden =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", seed);
        ASSERT_TRUE(garden);
        auto world = makeGardenWorld(fixture.root(), *garden, seed);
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
        auto other_ambient = (*world)->ambient_noises(1, 0);
        auto other_music = (*world)->music_track(1, 0);
        ASSERT_TRUE(other_ambient);
        ASSERT_TRUE(other_music);
        EXPECT_EQ(*other_ambient, *ambient);
        EXPECT_EQ(*other_music, *music);

        auto replacement = std::make_shared<FloatingDungeonWorldParameters>();
        replacement->nightAmbientNoises = "/sfx/night.ogg";
        ASSERT_TRUE((*world)->set_world_parameters(std::move(replacement)));
        auto next_ambient = (*world)->ambient_noises(0, y);
        ASSERT_TRUE(next_ambient && *next_ambient);
        EXPECT_NE(*next_ambient, *ambient);
        EXPECT_TRUE((*next_ambient)->daySounds.tracks.empty());
        EXPECT_EQ((*next_ambient)->nightSounds.tracks, StringList{"/sfx/night.ogg"});
        auto biome_music = (*world)->music_track(0, y);
        ASSERT_TRUE(biome_music);
        EXPECT_EQ(*biome_music, (*biome)->musicTrack);

        ASSERT_TRUE((*world)->set_world_parameters(*garden));
        auto biome_ambient = (*world)->ambient_noises(0, y);
        ASSERT_TRUE(biome_ambient);
        EXPECT_EQ(*biome_ambient, (*biome)->ambientNoises);
    });

const GameTestRegistration invalid_weather_replacement(
    "WeatherDomainTest", "InvalidReplacementPreservesTemplateWeather", [](GameTest& fixture) {
        constexpr std::uint64_t seed = 1234;
        auto parameters =
            generate_terrestrial_world_parameters(fixture.root(), "garden", "small", seed);
        if (!fixture.check(bool(parameters),
                           parameters ? "generate garden parameters" : parameters.error().what()))
            return;
        auto world = makeGardenWorld(fixture.root(), *parameters, seed);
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
        auto layer = layerAt(**world, height);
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
        auto new_layer = layerAt(**world, height);
        if (!fixture.check(new_layer && *new_layer, "find the repaired atmosphere layer"))
            return;
        fixture.check((*new_layer)->get().domain == std::optional<String>("atmosphere"),
                      "atmosphere now has its own weather domain");
        auto domain = (*world)->weather_domain("atmosphere");
        if (!fixture.check(domain && *domain, "find the new atmosphere weather domain"))
            return;
        fixture.check((*domain)->get().effectsMinHeight == height,
                      "effects begin at the atmosphere layer boundary");
        fixture.check(!(*domain)->get().pool.empty(), "populate the atmosphere weather pool");
    });

const GameTestRegistration terraform_retry(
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

        auto settings = fixture.rootSettings();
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

        constexpr std::uint64_t seed = 1234;
        auto parameters = generate_terrestrial_world_parameters(root, "garden", "small", seed);
        if (!fixture.check(bool(parameters),
                           parameters ? "generate garden parameters" : parameters.error().what()))
            return;
        (*parameters)->atmosphereLayer.primaryRegion.biome = "garden";
        SkyParameters initial_sky(SkyParameters{}, *parameters);
        initial_sky.seed = seed;
        auto world_template = WorldTemplate::create(root, *parameters, initial_sky, seed);
        if (!fixture.check(bool(world_template), world_template ? "create terrestrial template"
                                                                : world_template.error().what()))
            return;
        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(bool(storage),
                           storage ? "create ephemeral world storage" : storage.error().what()))
            return;
        auto world = WorldServer::create(root, *world_template, *storage);
        if (!fixture.check(bool(world), world ? "create the live world" : world.error().what()))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*world)->close()), "close the live world"); });

        auto clock = std::make_shared<Clock>(false);
        clock->set_time(345.0);
        (*world)->set_reference_clock(clock);
        auto old_sky = (*world)->sky();
        auto before = (*world_template)->store();
        if (!fixture.check(bool(before),
                           before ? "store the initial world template" : before.error().what()))
            return;

        Vec2F surface(500, (*parameters)->surfaceLayer.layerMinHeight);
        Vec2F atmosphere(500, (*parameters)->atmosphereLayer.layerMinHeight);
        auto surface_weather = (*world)->weather_list(surface);
        auto atmosphere_weather = (*world)->weather_list(atmosphere);
        if (!fixture.check(surface_weather && !surface_weather->empty(),
                           "surface has a weather pool") ||
            !fixture.check(atmosphere_weather && !atmosphere_weather->empty(),
                           "atmosphere has a weather pool") ||
            !fixture.check(bool((*world)->set_weather(surface, surface_weather->front(), true)),
                           "force surface weather") ||
            !fixture.check(bool((*world)->set_weather(atmosphere, atmosphere_weather->front(),
                                                      true)),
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
        (*assets)->hot_reload();
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto rejected = (*world)->set_planet_type(target, target);
            if (!fixture.check(!rejected, "reject terraforming while sky settings are invalid"))
                return;
            fixture.check(rejected.error().is<SkyException>(), rejected.error().what());
        }
        fixture.check((*world)->sky() == old_sky, "retain the active sky after failure");
        fixture.check((*world)->sky()->reference_clock() == clock,
                      "retain the active sky clock after failure");
        fixture.check((*world)->epoch_time() == 345.0, "retain the active sky time after failure");
        fixture.check((*world_template)->world_parameters() == *parameters,
                      "retain the active template parameters after failure");
        auto after_failure = (*world_template)->store();
        if (!fixture.check(bool(after_failure), after_failure ? "store the template after failure"
                                                              : after_failure.error().what()))
            return;
        fixture.check(*after_failure == *before,
                      "keep saved world and sky parameters unchanged after failure");
        fixture.check(!(*world)->pull_new_planet_type(),
                      "do not notify the universe of a rejected planet type");
        auto surface_after_failure = (*world)->active_weather(surface);
        auto atmosphere_after_failure = (*world)->active_weather(atmosphere);
        if (!fixture.check(surface_after_failure && atmosphere_after_failure,
                           "read active weather after failure"))
            return;
        fixture.check(*surface_after_failure == std::optional<String>(surface_weather->front()),
                      "retain active surface weather after failure");
        fixture.check(*atmosphere_after_failure ==
                          std::optional<String>(atmosphere_weather->front()),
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
        (*assets)->hot_reload();
        auto applied = (*world)->set_planet_type(target, target);
        if (!fixture.check(bool(applied), applied ? "retry the same terraforming request"
                                                  : applied.error().what()))
            return;
        auto committed = as<TerrestrialWorldParameters>((*world_template)->world_parameters());
        if (!fixture.check(bool(committed), "the committed world parameters are terrestrial"))
            return;
        fixture.check(committed->typeName == target, "publish the new planet type");
        fixture.check(committed->primaryBiome == target, "publish the new primary biome");
        fixture.check(committed->terraformed, "mark the world terraformed");
        auto replacement_sky = (*world)->sky();
        fixture.check(replacement_sky != old_sky, "replace the active sky on success");
        fixture.check(replacement_sky->reference_clock() == clock, "carry over the sky clock");
        fixture.check((*world)->epoch_time() == 345.0, "carry over the sky time");
        fixture.check(replacement_sky->seed() == (*world_template)->sky_parameters().seed,
                      "active and template sky seeds agree");
        auto after_retry = (*world_template)->store();
        if (!fixture.check(bool(after_retry), after_retry ? "store the template after retry"
                                                          : after_retry.error().what()))
            return;
        fixture.check(*after_retry != *before, "save the committed parameters after retry");
        auto surface_after_retry = (*world)->active_weather(surface);
        auto atmosphere_after_retry = (*world)->active_weather(atmosphere);
        if (!fixture.check(surface_after_retry && atmosphere_after_retry,
                           "read active weather after retry"))
            return;
        fixture.check(!*surface_after_retry, "replace the old surface weather on commit");
        fixture.check(*atmosphere_after_retry == std::optional<String>(atmosphere_weather->front()),
                      "keep the independent atmosphere weather on commit");
        fixture.check((*world)->pull_new_planet_type() == std::optional(std::pair(target, target)),
                      "notify the universe of the committed planet type");

        std::shared_ptr<WorldParametersUpdatePacket> shared_packet;
        for (auto client : clients) {
            auto packets = (*world)->get_outgoing_packets(client);
            if (!fixture.check(bool(packets),
                               packets ? "drain packets after retry" : packets.error().what()) ||
                !fixture.check(packets->size() == 1, "queue one update per client after retry"))
                return;
            auto packet = as<WorldParametersUpdatePacket>((*packets)[0]);
            if (!fixture.check(bool(packet), "the queued packet is a world parameters update"))
                return;
            if (!shared_packet)
                shared_packet = std::move(packet);
            else
                fixture.check(packet == shared_packet, "both clients share the prepared packet");
        }
        auto decoded = net_load_visitable_world_parameters(shared_packet->parametersData);
        if (!fixture.check(bool(decoded), decoded ? "decode the queued world parameters"
                                                  : decoded.error().what()) ||
            !fixture.check(bool(*decoded), "the queued packet contains world parameters"))
            return;
        auto stored_payload = (*decoded)->store();
        auto stored_committed = committed->store();
        if (!fixture.check(stored_payload && stored_committed,
                           "store the queued and committed parameters"))
            return;
        fixture.check(*stored_payload == *stored_committed,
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
