import star.json;
import star.json_extra;
import star.list;
import star.hash;
import star.data_stream;
import star.string_view;
import star.asset_path;
import star.ref_ptr;
import star.string;
import star.file;
import star.format;
import std;
import star.assets;
import star.data_stream_devices;
import star.data_stream_extra;
import star.audio;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.random;
import star.logging;
import star.effect_source_database;
import star.effect_emitter;
import star.entity_rendering;
import star.entity_rendering_types;
import star.particle;
import star.particle_database;
import star.set;
import star.net_compatibility;
import star.mixer;
import star.object;
import star.object_database;
import star.item;
import star.item_descriptor;
import star.item_drop;
import star.tile_damage;
import star.tile_entity;
import star.universe_client;
import star.world_client;
import star.world_server;
import star.net_packets;
import star.warping;
import star.game_types;
import star.rect;
import star.algorithm;

#include "gtest/gtest.h"

import star.test_assets;

using namespace Star;

const GameTestRegistration EFFECT_SOURCE_PARTICLE_CACHE(
    "EffectSourceTest", "LazyParticleChoicesRetainOwnedResultsAndStageErrors",
    [](GameTest& fixture) {
        Json definition =
            JsonObject{{"duration", 1},
                       {"durationVariance", 0},
                       {"loops", true},
                       {"start",
                        JsonObject{{"particles", JsonArray{JsonArray{"start-a", "start-b"}}}}},
                       {"particles", JsonArray{JsonArray{"loop"}}},
                       {"stop", JsonObject{{"particles", JsonArray{7}}}}};
        auto source = EffectSource::create(fixture.root(), "normal", definition);
        ASSERT_TRUE(source);
        auto initial = (*source)->particles();
        ASSERT_TRUE(initial);
        EXPECT_EQ(*initial, (List<String>{"start-a", "start-b"}));
        (*initial)[0] = "caller-owned change";
        auto repeated = (*source)->particles();
        ASSERT_TRUE(repeated);
        EXPECT_EQ(*repeated, (List<String>{"start-a", "start-b"}));
        (*source)->finish_event_collection();
        (*source)->tick(2);
        auto loop = (*source)->particles();
        ASSERT_TRUE(loop);
        EXPECT_EQ(*loop, (List<String>{"loop"}));
        (*source)->finish_event_collection();
        auto afterCollection = (*source)->particles();
        ASSERT_TRUE(afterCollection);
        EXPECT_EQ(*afterCollection, List<String>{});
        (*source)->stop();
        (*source)->tick(0);
        auto final = (*source)->particles();
        ASSERT_FALSE(final);
        EXPECT_TRUE(final.error().is<JsonException>());
        auto repaired =
            definition.set("stop", JsonObject{{"particles", JsonArray{JsonArray{"stop"}}}});
        ASSERT_TRUE(repaired);
        auto replacement = EffectSource::create(fixture.root(), "normal", *repaired);
        ASSERT_TRUE(replacement);
        (*replacement)->finish_event_collection();
        (*replacement)->stop();
        (*replacement)->tick(0);
        auto freshFinal = (*replacement)->particles();
        ASSERT_TRUE(freshFinal);
        EXPECT_EQ(*freshFinal, (List<String>{"stop"}));
    });

const GameTestRegistration EFFECT_DUPLICATE_KINDS(
    "EffectSourceTest", "RejectsCaseAliasesInEitherFileOrder", [](GameTest& fixture) {
        for (bool reversed : {false, true}) {
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            String mixed = R"({"kind":"Spark"})";
            String lower = R"({"kind":"spark"})";
            auto root = effect_test_root(fixture, *directory,
                                         {{"first.effectsource", reversed ? mixed : lower},
                                          {"second.effectsource", reversed ? lower : mixed}});
            if (!GameTest::check(bool(root), root ? "open duplicate fixture" : root.error().what()))
                return;
            auto assets = (*root)->assets();
            if (!GameTest::check(bool(assets), "open duplicate fixture assets"))
                return;
            auto paths = (*assets)->scan_extension("effectsource");
            if (!GameTest::check(paths && paths->get().size() == 2,
                                 "find both effect sources in scan order"))
                return;
            auto const& duplicatePath = std::next(paths->get().begin())->string();
            auto duplicate = (*assets)->json(duplicatePath);
            auto kind =
                duplicate ? duplicate->get<String>("kind") : std::unexpected(duplicate.error());
            if (!GameTest::check(bool(kind), "read the second asset's exact kind spelling"))
                return;

            auto database = (*root)->content().get<EffectSourceDatabase>();
            if (!GameTest::check(!database,
                                 "reject case-insensitive duplicates even without definitions"))
                return;
            auto const& summary = database.error().diagnostic_summary();
            GameTest::check(summary && summary->asset == duplicatePath.utf8() &&
                                summary->operation == "Loading effect source" &&
                                summary->assetProvider.contains(
                                    File::relative_to(*directory, "assets").utf8()) &&
                                summary->reason.contains(
                                    Star::format("Duplicate effect source asset kind Name {}.",
                                                 *kind)),
                            "diagnose the second source's actual path, provider, and original kind "
                            "spelling");
        }
    });

const GameTestRegistration EFFECT_DEFINITION_SNAPSHOTS(
    "EffectSourceTest", "ValidatesDefinitionOnUseAndKeepsRetiredSnapshots", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(
            fixture, *directory,
            {{"missing.effectsource", R"({"kind":"Missing"})"},
             {"wrong.effectsource", R"({"kind":"Wrong","definition":[]})"},
             {"null.effectsource", R"({"kind":"Null","definition":null})"},
             {"retained.effectsource",
              R"({"kind":"Retained","definition":{"start":{"particles":[["old"]]}}})"}});
        if (!GameTest::check(bool(root), root ? "open snapshot fixture" : root.error().what()))
            return;
        auto& random = (*root)->random();
        constexpr std::uint64_t SEED = 0x535041524bull;
        random.seed(SEED);
        auto oldDatabase = (*root)->content().get<EffectSourceDatabase>();
        if (!GameTest::check(bool(oldDatabase),
                             "register kinds without validating their definitions"))
            return;
        for (String const& kind : StringList{"mISSING", "wRONG", "nULL"}) {
            auto rejected = (*oldDatabase)->create_source(kind, "hand");
            GameTest::check(!rejected && rejected.error().is<JsonException>(),
                            Star::format("instantiating kind '{}' validates its missing or "
                                         "non-object definition",
                                         kind));
        }
        auto unknown = (*oldDatabase)->create_source("NotRegistered", "hand");
        GameTest::check(!unknown && unknown.error().what().contains("NotRegistered"),
                        "unknown-kind lookup preserves the caller's spelling");
        GameTest::check(random.next_u64() == RandomSource(SEED).next_u64(),
                        "registration and rejected definitions do not consume RNG");

        auto retained = (*oldDatabase)->create_source("rETAINED", "hand");
        if (!GameTest::check(retained && (*retained)->effect_spawn_location() == String("hand"),
                             "instantiate the original definition with the suggested location"))
            return;
        auto path =
            File::relative_to(File::relative_to(*directory, "assets"), "retained.effectsource");
        auto rewritten = File::write_file(
            String(
                R"({"kind":"Retained","definition":{"location":"back","start":{"particles":[["new"]]}}})"),
            path);
        if (!GameTest::check(rewritten && (*root)->reload(), "replace the asset and reload Root"))
            return;
        auto newDatabase = (*root)->content().get<EffectSourceDatabase>();
        if (!GameTest::check(newDatabase && *newDatabase != *oldDatabase,
                             "open the replacement catalog"))
            return;
        auto fromOld = (*oldDatabase)->create_source("Retained", "hand");
        auto fromNew = (*newDatabase)->create_source("Retained", "hand");
        if (!GameTest::check(fromOld && fromNew &&
                                 (*fromOld)->effect_spawn_location() == String("hand") &&
                                 (*fromNew)->effect_spawn_location() == String("back"),
                             "old and new catalogs keep their own locations"))
            return;

        std::weak_ptr oldLifetime(*oldDatabase);
        oldDatabase->reset();
        if (!GameTest::check(oldLifetime.expired(),
                             "retire the old catalog before reading its instances' stages"))
            return;
        auto initial = (*retained)->particles();
        auto retired = (*fromOld)->particles();
        auto replacement = (*fromNew)->particles();
        GameTest::check(initial && retired && replacement && *initial == List<String>{"old"} &&
                            *retired == *initial && *replacement == List<String>{"new"},
                        "lazy stage reads retain the original definition after catalog retirement");
    });

const GameTestRegistration EFFECT_PARTICLE_PAYLOAD(
    "EffectSourceTest", "ParticleHelperPreservesChoiceOrderPositionsAndRandomDraws",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(
            fixture, *directory,
            {{"spark.particle",
              R"({"kind":"Spark","definition":{"type":"ember","size":4,"position":[4,5],"variance":{"size":0.5}}})"}});
        if (!GameTest::check(bool(root),
                             root ? "open effect particle fixture" : root.error().what()))
            return;
        if (!GameTest::check(bool((*root)->content().get<ParticleDatabase>()),
                             "warm the named particle catalog"))
            return;
        Json const named("sPaRk");
        Json const inlineDefinition = JsonObject{{"type", "streak"},
                                                 {"size", 2},
                                                 {"position", JsonArray{1, 2}},
                                                 {"variance", Json()}};
        Vec2F const offset(10, 20);
        constexpr std::uint64_t SEED = 0x535041524bull;
        auto& random = (*root)->random();
        random.seed(SEED);
        RandomSource oracle(SEED);
        auto checkParticles = [&](Json const& config, std::initializer_list<Particle::Type> types) {
            auto particles = particles_from_definition(**root, config, offset);
            if (!GameTest::check(particles && particles->size() == types.size(),
                                 particles ? "selected particle count matches"
                                           : particles.error().what()))
                return false;
            std::size_t index = 0;
            for (auto type : types) {
                bool const isNamed = type == Particle::Type::Ember;
                auto sizeDraw = oracle.uniform_float() * 2.0f - 1.0f;
                for (unsigned draw = 1; draw < 11; ++draw)
                    oracle.uniform_float();
                auto const& particle = (*particles)[index++];
                if (!GameTest::check(particle.type == type &&
                                         std::abs(particle.size -
                                                  (isNamed ? 4 + 0.5f * sizeDraw : 2)) < 0.0001f &&
                                         particle.position ==
                                             (isNamed ? Vec2F(4, 5) : offset + Vec2F(1, 2)),
                                     "selection preserves particle order and variance; only inline "
                                     "particles receive the offset"))
                    return false;
            }
            return GameTest::check(random.next_u64() == oracle.next_u64(),
                                   "particle helper preserves the next RNG value");
        };
        if (!checkParticles(named, {Particle::Type::Ember}) ||
            !checkParticles(inlineDefinition, {Particle::Type::Streak}) ||
            !checkParticles(Json(), {}) || !checkParticles(JsonArray{}, {}))
            return;

        auto first = oracle.uniform_uint(1) == 0 ? Particle::Type::Ember : Particle::Type::Streak;
        auto second =
            first == Particle::Type::Ember ? Particle::Type::Streak : Particle::Type::Ember;
        if (!checkParticles(JsonArray{JsonArray{named, inlineDefinition},
                                      JsonArray{inlineDefinition, named}},
                            {first, second}))
            return;
        oracle.uniform_uint(0);
        if (!checkParticles(JsonArray{Json()}, {}))
            return;
        oracle.uniform_uint(0);
        if (!checkParticles(JsonArray{JsonArray{}}, {}))
            return;

        oracle.uniform_uint(0);
        auto invalid = particles_from_definition(**root, JsonArray{JsonArray{Json()}}, offset);
        GameTest::
            check(!invalid && invalid.error().is<JsonException>() &&
                      random.next_u64() == oracle.next_u64(),
                  "null inside a selected particle list is invalid; a null selection is empty");
    });

const GameTestRegistration EFFECT_SOUND_PAYLOAD(
    "EffectSourceTest", "SoundHelperPreservesChoiceOrderPositionsAndRandomDraws",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(fixture, *directory, {});
        if (!GameTest::check(bool(root), root ? "open effect sound fixture" : root.error().what()))
            return;
        auto assets = (*root)->assets();
        if (!GameTest::check(bool(assets), "open effect sound assets"))
            return;
        auto clip = (*assets)->audio("/loop.wav");
        if (!GameTest::check(bool(clip), "load the reference PCM clip"))
            return;
        Json const resource("/loop.wav");
        Json const configured =
            JsonObject{{"resource", resource},     {"volume", 0.5}, {"pitch", 0.5},
                       {"pitchVariability", 0.25}, {"loops", 2},    {"audioRangeMultiplier", 3}};
        Vec2F const position(9, 12);
        constexpr std::uint64_t SEED = 0x535041524bull;
        auto& random = (*root)->random();
        random.seed(SEED);
        RandomSource oracle(SEED);
        auto checkSounds = [&](Json const& config, std::initializer_list<bool> configuredEntries) {
            auto sounds = sounds_from_definition(**root, config, position);
            if (!GameTest::check(sounds && sounds->size() == configuredEntries.size(),
                                 sounds ? "selected sound count matches" : sounds.error().what()))
                return false;
            std::size_t index = 0;
            for (bool isConfigured : configuredEntries) {
                auto pitchDraw = oracle.uniform_float() * 2.0f - 1.0f;
                auto const& sound = (*sounds)[index++];
                int const loops = isConfigured ? 2 : 0;
                if (!GameTest::check(sound->position() == position && sound->loops() == loops &&
                                         sound->range_multiplier() == (isConfigured ? 3.0f : 1.0f),
                                     "sound order, position, loop count, and range match the "
                                     "selected entries"))
                    return false;
                auto reference = AudioInstance::create(**clip);
                if (!GameTest::check(bool(reference), "create the independent sound reference"))
                    return false;
                (*reference)->set_position(position);
                (*reference)->set_loops(loops);
                (*reference)->set_volume(isConfigured ? 0.5f : 1.0f);
                (*reference)->set_pitch_multiplier(isConfigured ? 0.5f + 0.25f * pitchDraw : 1.0f);
                Mixer actualMixer((*root)->logger(), 8000, 1),
                    referenceMixer((*root)->logger(), 8000, 1);
                std::array<std::int16_t, 8> actualPcm, referencePcm;
                if (!GameTest::check(actualMixer.play(sound) && referenceMixer.play(*reference) &&
                                         actualMixer.read(actualPcm, actualPcm.size()) &&
                                         referenceMixer.read(referencePcm, referencePcm.size()),
                                     "mix a short PCM sample from each sound"))
                    return false;
                if (!GameTest::check(actualPcm == referencePcm &&
                                         std::ranges::any_of(referencePcm,
                                                             [](std::int16_t value) {
                                                                 return value != 0;
                                                             }),
                                     "the public helper preserves sound volume and sampled pitch"))
                    return false;
            }
            return GameTest::check(random.next_u64() == oracle.next_u64(),
                                   "sound helper preserves the next RNG value");
        };
        if (!checkSounds(resource, {false}) || !checkSounds(configured, {true}) ||
            !checkSounds(Json(), {}) || !checkSounds(JsonArray{}, {}))
            return;

        auto configuredFirst = oracle.uniform_uint(1) == 0;
        if (!checkSounds(JsonArray{JsonArray{configured, resource},
                                   JsonArray{resource, configured}},
                         {configuredFirst, !configuredFirst}))
            return;
        oracle.uniform_uint(0);
        if (!checkSounds(JsonArray{Json()}, {}))
            return;
        oracle.uniform_uint(0);
        if (!checkSounds(JsonArray{JsonArray{}}, {}))
            return;

        oracle.uniform_uint(0);
        auto invalid = sounds_from_definition(**root, JsonArray{JsonArray{Json()}}, position);
        GameTest::check(!invalid && invalid.error().is<JsonException>() &&
                            random.next_u64() == oracle.next_u64(),
                        "null inside a selected sound list is invalid; a null selection is empty");
    });

const GameTestRegistration PARTICLE_CATALOG_DUPLICATE_KINDS(
    "ParticleDatabase", "CaseAliasesAttributeDuplicatesToTheSecondDefinition",
    [](GameTest& fixture) {
        for (bool reversed : {false, true}) {
            SCOPED_TRACE(reversed);
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            String mixed = R"({"kind":"Spark","definition":{}})";
            String lower = R"({"kind":"spark","definition":{}})";
            auto root = effect_test_root(fixture, *directory,
                                         {{"first.particle", reversed ? mixed : lower},
                                          {"second.particle", reversed ? lower : mixed}});
            ASSERT_TRUE(root) << root.error().what();
            auto assets = (*root)->assets();
            ASSERT_TRUE(assets) << assets.error().what();
            auto files = (*assets)->scan_extension("particle");
            ASSERT_TRUE(files) << files.error().what();
            ASSERT_EQ(files->get().size(), 2u);
            auto const& duplicatePath = std::next(files->get().begin())->string();
            auto duplicate = (*assets)->json(duplicatePath);
            ASSERT_TRUE(duplicate) << duplicate.error().what();
            auto duplicateKind = duplicate->get<String>("kind");
            ASSERT_TRUE(duplicateKind) << duplicateKind.error().what();

            auto database = (*root)->content().get<ParticleDatabase>();
            ASSERT_FALSE(database);
            auto const& summary = database.error().diagnostic_summary();
            ASSERT_TRUE(summary);
            EXPECT_EQ(summary->asset, duplicatePath.utf8());
            EXPECT_EQ(summary->operation, "Loading particle");
            EXPECT_TRUE(
                summary->assetProvider.contains(File::relative_to(*directory, "assets").utf8()));
            EXPECT_TRUE(summary->reason.contains(
                Star::format("Duplicate particle asset kind Name {}.", *duplicateKind)));
        }
    });

const GameTestRegistration PARTICLE_CATALOG_VARIANTS(
    "ParticleDatabase", "NamedAndInlineDirectAndReusableParticlesMatchEveryDraw",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        String definition = R"({
      "type":"textured","image":"spark.png","size":20,"position":[21,22],
      "initialVelocity":[23,24],"finalVelocity":[25,26],"rotation":60,"angularVelocity":120,
      "approach":[27,28],"length":29,"timeToLive":30,
      "variance":{"size":1,"position":[2,3],"initialVelocity":[4,5],"finalVelocity":[6,7],
        "rotation":30,"angularVelocity":45,"length":10,"timeToLive":11}
    })";
        auto root =
            effect_test_root(fixture, *directory,
                             {{"spark.particle",
                               String(R"({"kind":"SpArK","definition":)") + definition + "}"}});
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<ParticleDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto mixedConfig = (*database)->config("SpArK");
        ASSERT_TRUE(mixedConfig) << mixedConfig.error().what();
        EXPECT_EQ((*mixedConfig)->kind(), String("SpArK"));
        for (String const& spelling : {String("spark"), String("SPARK"), String("sPaRk")}) {
            auto config = (*database)->config(spelling);
            ASSERT_TRUE(config) << config.error().what();
            EXPECT_EQ(*config, *mixedConfig);
        }
        EXPECT_FALSE((*database)->config("missing"));

        auto inlineConfig = Json::parse(definition);
        ASSERT_TRUE(inlineConfig) << inlineConfig.error().what();
        auto zeroVarianceConfig =
            Json::parse(R"({"type":"ember","size":20,"variance":{"length":0}})");
        ASSERT_TRUE(zeroVarianceConfig) << zeroVarianceConfig.error().what();
        Json const name("sPaRk");
        constexpr std::uint64_t SEED = 0x535041524bull;
        auto& random = (*root)->random();
        struct VariantCase {
            Json const& specification;
            Json const& definition;
            String relativePath;
            bool zeroVariance = false;
        };
        for (auto const& test :
             std::array{VariantCase{name, *inlineConfig, ""},
                        VariantCase{*inlineConfig, *inlineConfig, "/local/definition.animation"},
                        VariantCase{*zeroVarianceConfig, *zeroVarianceConfig, "", true}}) {
            auto base = Particle::create(**root, test.definition, test.relativePath);
            ASSERT_TRUE(base) << base.error().what();
            random.seed(SEED);
            RandomSource oracle(SEED);
            auto creator = (*database)->particle_creator(test.specification, test.relativePath);
            ASSERT_TRUE(creator) << creator.error().what();
            for (unsigned trial = 0; trial != 4; ++trial) {
                std::array<float, 11> draws;
                for (auto& draw : draws)
                    draw = oracle.uniform_float() * 2.0f - 1.0f;
                Particle actual;
                if ((trial & 1) == 0) {
                    auto direct = (*database)->particle(test.specification, test.relativePath);
                    ASSERT_TRUE(direct) << direct.error().what();
                    actual = std::move(*direct);
                } else {
                    actual = (*creator)();
                }
                auto delta = [&](std::size_t index, float scale) {
                    return test.zeroVariance ? 0.0f : draws[index] * scale;
                };
                EXPECT_FLOAT_EQ(actual.size, base->size + delta(0, 1));
                EXPECT_FLOAT_EQ(actual.position[0], base->position[0] + delta(1, 2));
                EXPECT_FLOAT_EQ(actual.position[1], base->position[1] + delta(2, 3));
                EXPECT_FLOAT_EQ(actual.velocity[0], base->velocity[0] + delta(3, 4));
                EXPECT_FLOAT_EQ(actual.velocity[1], base->velocity[1] + delta(4, 5));
                EXPECT_FLOAT_EQ(actual.finalVelocity[0], base->finalVelocity[0] + delta(5, 6));
                EXPECT_FLOAT_EQ(actual.finalVelocity[1], base->finalVelocity[1] + delta(6, 7));
                EXPECT_FLOAT_EQ(actual.rotation,
                                base->rotation + delta(7, 30 * std::numbers::pi / 180.0f));
                EXPECT_FLOAT_EQ(actual.angularVelocity,
                                base->angularVelocity + delta(8, 45 * std::numbers::pi / 180.0f));
                EXPECT_FLOAT_EQ(actual.length, base->length + delta(9, 10));
                EXPECT_FLOAT_EQ(actual.timeToLive, base->timeToLive + delta(10, 11));
                EXPECT_EQ(actual.baseSize, base->baseSize);
                EXPECT_EQ(actual.approach, base->approach);
                EXPECT_EQ(actual.string, base->string);
                EXPECT_EQ(random.next_u64(), oracle.next_u64());
            }
        }
    });

const GameTestRegistration EFFECT_IDENTITY_WIRE(
    "EffectSourceTest", "CanonicalRunningIdentityPreservesRawWireAndDisk", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(
            fixture, *directory,
            {{"spark.effectsource",
              R"({"kind":"Spark","definition":{"duration":200,"start":{"sounds":"/loop.wav"}}})"},
             {"pulse.effectsource",
              R"({"kind":"Pulse","definition":{"start":{"sounds":"/loop.wav"}}})"},
             {"invalid.particle", R"({"kind":false})"}});
        ASSERT_TRUE(root) << root.error().what();
        auto master = EffectEmitter::create(**root);
        auto slave = EffectEmitter::create(**root);
        ASSERT_TRUE(master);
        ASSERT_TRUE(slave);
        EffectEventSink sink;
        ASSERT_TRUE((*master)->collect_render_events(sink));
        ASSERT_TRUE((*slave)->collect_render_events(sink));
        (*master)->add_effect_sources("hand", {"SPARK", "spark"});
        ASSERT_TRUE((*master)->tick(0, EntityMode::Master));
        auto disk = Json::parse(
            R"({"activeSources":[{"position":"hand","source":"SPARK"},{"position":"hand","source":"spark"}]})");
        ASSERT_TRUE(disk);
        EXPECT_EQ((*master)->to_json(), *disk);
        Set<std::pair<String, String>> const raw{{"hand", "SPARK"}, {"hand", "spark"}};
        DataStreamBuffer packet, legacy;
        ASSERT_TRUE(legacy << raw);
        ASSERT_TRUE((*master)->net_store(packet, {}));
        EXPECT_TRUE(std::ranges::equal(packet.span(), legacy.span()));
        ASSERT_TRUE(packet.seek(0));
        ASSERT_TRUE((*slave)->net_load(packet, {}));
        ASSERT_TRUE((*slave)->tick(0, EntityMode::Slave));
        ASSERT_TRUE((*slave)->collect_render_events(sink));
        EXPECT_TRUE(sink.accepted.empty());  // Preserve the batch until the mount exists.
        (*slave)->set_source_position("hand", {1, 2});
        ASSERT_TRUE((*slave)->collect_render_events(
            sink));  // Pure audio must not load the invalid particle DB.
        ASSERT_EQ(sink.accepted, "a");
        for (auto const& spelling : StringList{"sParK", "spark", "SPARK"}) {
            Json updated =
                JsonObject{{"activeSources",
                            JsonArray{JsonObject{{"position", "hand"}, {"source", spelling}}}}};
            ASSERT_TRUE((*slave)->from_json(updated));
            ASSERT_TRUE((*slave)->tick(0, EntityMode::Slave));
            ASSERT_TRUE((*slave)->collect_render_events(sink));
            EXPECT_EQ((*slave)->to_json(), updated);
            EXPECT_EQ(sink.accepted, "a");
        }
        // Expiry, unlike a mere case change, must restart a still-requested one-shot.
        (*master)->reset();
        (*master)->set_source_position("hand", {5, 6});
        for (std::size_t frame = 0; frame != 5; ++frame) {
            (*master)->add_effect_sources("hand", {"PULSE"});
            ASSERT_TRUE((*master)->tick(0, EntityMode::Master));
            ASSERT_TRUE((*master)->collect_render_events(sink));
        }
        EXPECT_EQ(sink.accepted, "aaaa");  // start, final, start, final, start

        // Rejected and unmounted sources precede the good source in wire order.
        (*master)->reset();
        for (std::size_t frame = 0; frame != 2; ++frame) {
            (*master)->add_effect_sources("absent", {"Spark", "unknown"});
            (*master)->add_effect_sources("hand", {"Spark"});
            ASSERT_TRUE((*master)->tick(0, EntityMode::Master));
            ASSERT_TRUE((*master)->collect_render_events(sink));
            EXPECT_EQ(sink.accepted, "aaaaa");
        }
        auto requested = (*master)->to_json();
        ASSERT_TRUE(requested);
        EXPECT_EQ(requested->query("activeSources[1].source"), Json("unknown"));
        ASSERT_TRUE((*master)->tick(0, EntityMode::Master));
        (*master)->set_source_position("absent", {2, 3});
        ASSERT_TRUE((*master)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "aaaaa");
        (*master)->add_effect_sources("absent", {"Spark"});
        ASSERT_TRUE((*master)->tick(0, EntityMode::Master));
        ASSERT_TRUE((*master)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "aaaaaa");
    });

const GameTestRegistration EFFECT_EMISSION_RETRY(
    "EffectSourceTest", "RetriesOnlyUnacceptedEventsWithoutNewDraws", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(
            fixture, *directory,
            {{"sample.particle",
              R"({"kind":"sample","definition":{"type":"ember","variance":{"position":[1,1]}}})"},
             {"burst.effectsource", R"({
      "kind":"Burst","definition":{"duration":100,"start":{"particles":[["sample","sample"]]},
      "sounds":[[{"resource":"/loop.wav","loops":-1,"pitchVariability":0.2},
                 {"resource":"/loop.wav","loops":-1,"pitchVariability":0.2}]]}})"}});
        ASSERT_TRUE(root) << root.error().what();
        // Database construction is outside the compared RNG sequences.
        ASSERT_TRUE((*root)->content().get<EffectSourceDatabase>());
        ASSERT_TRUE((*root)->content().get<ParticleDatabase>());
        List<Vec2F> baselineParticles;
        std::uint64_t baselineRng = 0;
        for (auto failure : std::array<std::optional<std::size_t>, 4>{std::nullopt, 1u, 3u, 4u}) {
            (*root)->random().seed(0x535041524bull);
            auto emitter = EffectEmitter::create(**root);
            ASSERT_TRUE(emitter);
            EffectEventSink sink;
            ASSERT_TRUE((*emitter)->collect_render_events(sink));
            (*emitter)->set_source_position("a", {5, 6});
            (*emitter)->set_source_position("b", {7, 8});
            (*emitter)->add_effect_sources("a", {"burst"});
            (*emitter)->add_effect_sources("b", {"BURST"});
            ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
            sink.failAt = failure;
            auto result = (*emitter)->collect_render_events(sink);
            if (failure) {
                ASSERT_FALSE(result);
                ASSERT_EQ(sink.accepted.size(), *failure);
                auto particleIndex = sink.particles.size();
                auto audioIndex = sink.sounds.size();
                ASSERT_TRUE((*emitter)->collect_render_events(sink));
                if (sink.rejectedParticle) {
                    ASSERT_LT(particleIndex, sink.particles.size());
                    EXPECT_EQ(sink.particles[particleIndex], *sink.rejectedParticle);
                }
                if (sink.rejectedAudio) {
                    ASSERT_LT(audioIndex, sink.sounds.size());
                    EXPECT_EQ(sink.sounds[audioIndex], sink.rejectedAudio);
                }
            } else {
                ASSERT_TRUE(result) << result.error().what();
            }
            ASSERT_EQ(sink.accepted, "ppaappaa");
            ASSERT_TRUE((*emitter)->collect_render_events(sink));
            ASSERT_EQ(sink.accepted, "ppaappaa");
            auto next = (*root)->random().next_u64();
            if (!failure) {
                baselineParticles = sink.particles;
                baselineRng = next;
            } else {
                EXPECT_EQ(sink.particles, baselineParticles);
                EXPECT_EQ(next, baselineRng);
            }
            // Stopping the sources must still stop the exact main loops handed to the sink.
            Mixer mixer((*root)->logger(), 8000, 1);
            for (auto const& sound : sink.sounds) {
                EXPECT_EQ(sound->loops(), -1);
                ASSERT_TRUE(mixer.play(sound));
            }
            for (std::size_t frame = 0; frame < 2; ++frame) {
                ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
                ASSERT_TRUE((*emitter)->collect_render_events(sink));
            }
            std::array<std::int16_t, 8> samples;
            ASSERT_TRUE(mixer.read(samples, samples.size()));
            for (auto const& sound : sink.sounds)
                EXPECT_TRUE(sound->finished());
        }
        // A reset discards a rejected submission, even when the same source is requested again.
        auto emitter = EffectEmitter::create(**root);
        ASSERT_TRUE(emitter);
        EffectEventSink sink;
        ASSERT_TRUE((*emitter)->collect_render_events(sink));
        (*emitter)->set_source_position("a", {0, 0});
        (*emitter)->add_effect_sources("a", {"burst"});
        ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
        sink.failAt = 1;
        ASSERT_FALSE((*emitter)->collect_render_events(sink));
        (*emitter)->reset();
        (*emitter)->set_source_position("a", {100, 100});
        (*emitter)->add_effect_sources("a", {"burst"});
        ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
        ASSERT_TRUE((*emitter)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "pppaa");
        ASSERT_EQ(sink.particles.size(), 3u);
        EXPECT_GT(sink.particles[1][0], 98);
    });

const GameTestRegistration OBJECT_EVENT_RETRY(
    "ObjectRenderTest", "RetriesRejectedItemsAndPreservesRandomStream", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(fixture, *directory,
                                     {{"event-retry-probe.object", R"({
      "objectName":"event-retry-probe","hasObjectItem":false,"health":10,
      "soundEffect":"/loop.wav","soundEffectRangeMultiplier":4,
      "damageTable":{"damageFactors":{"blockish":1},"damageRecovery":0,"maximumEffectTime":1},
      "orientations":[{"imageLayers":[],"spaces":[[0,0],[1,0]],"anchors":[]}],
      "particleEmitters":[
        {"emissionRate":1,"emissionVariance":0.2,"placeInSpaces":true,
         "particle":{"type":"text","text":"configured-a"},"particleVariance":{"position":[1,1]}},
        {"emissionRate":1,"emissionVariance":0.2,
         "particle":{"type":"text","text":"configured-b"},"particleVariance":{"position":[1,1]}}
      ],
      "animation":{"animatedParts":{"stateTypes":{"probe":{"default":"idle","states":{
        "idle":{"properties":{"persistentSound":"/loop.wav","persistentSoundRangeMultiplier":2,
                              "immediateSound":"/loop.wav","immediateSoundRangeMultiplier":3}}
      }}}},"particleEmitters":{"probe":{"active":true,"particles":[
        {"particle":{"type":"text","text":"animator-a","variance":{"position":[1,1]}}},
        {"particle":{"type":"text","text":"animator-b","variance":{"position":[1,1]}}}
      ]}}},
      "animationScripts":["/event-retry-probe.lua"]
    })"},
                                      {"event-retry-probe.lua", R"(
      function init()
        localAnimator.spawnParticle({type="text", text="scripted-a", variance={position={1,1}}}, {10,20})
        localAnimator.spawnParticle({type="text", text="scripted-b", variance={position={1,1}}}, {30,40})
        localAnimator.playAudio("/loop.wav", 0, 0.25)
        localAnimator.playAudio("/loop.wav", 0, 0.75)
      end
    )"}},
                                     true);
        ASSERT_TRUE(root) << root.error().what();
        auto& game = **root;
        auto assets = game.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_TRUE((*assets)->audio("/loop.wav"));
        ASSERT_TRUE(game.content().get<ParticleDatabase>());

        // Start a real headless client world by pumping its handshake without running a
        // background simulation that could consume the fixture's seeded random stream.
        auto universe =
            UniverseClient::create(game, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto storage = File::ephemeral_file(game.random());
        ASSERT_TRUE(storage);
        auto server = WorldServer::create(game, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto closeServer = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto client = WorldClient::create(game, MAIN_CLIENT_WORLD_ID, **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto closeClient = make_scope_exit([&] { EXPECT_TRUE((*client)->close()); });
        auto accepted = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                              SpawnTargetPosition(Vec2F(31, 42)), true);
        ASSERT_TRUE(accepted) << accepted.error().what();
        ASSERT_TRUE(*accepted);
        auto startPackets = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(startPackets) << startPackets.error().what();
        auto started = (*client)->handle_incoming_packets(*startPackets);
        ASSERT_TRUE(started) << started.error().what();
        auto acknowledged = (*server)->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                               (*client)->get_outgoing_packets());
        ASSERT_TRUE(acknowledged) << acknowledged.error().what();
        ASSERT_EQ((*client)->connection(), MIN_CLIENT_CONNECTION_ID);
        auto objects = game.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();
        auto master = (*objects)->create_object("event-retry-probe");
        ASSERT_TRUE(master) << master.error().what();
        TileEntity& masterTile = **master;
        ASSERT_TRUE(masterTile.set_tile_position({31, 42}));
        ASSERT_TRUE((*master)->init(**server, 1, EntityMode::Master));
        auto releaseMaster = make_scope_exit([&] { EXPECT_TRUE((*master)->uninit()); });
        auto stored = (*master)->net_store();
        ASSERT_TRUE(stored) << stored.error().what();
        auto state = (*master)->write_net_state();
        ASSERT_TRUE(state) << state.error().what();

        using SoundFingerprint = std::tuple<int, float, std::optional<Vec2F>, double>;
        List<Vec2F> baselineParticles;
        List<SoundFingerprint> baselineSounds;
        std::uint64_t baselineRng = 0;
        for (auto failure :
             std::array<std::optional<std::size_t>, 7>{std::nullopt, 1u, 2u, 4u, 6u, 8u, 10u}) {
            SCOPED_TRACE(failure.value_or(11u));
            auto object = (*objects)->net_load_object(*stored);
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->read_net_state(state->first));
            game.random().seed(0x4f424a454354ull);
            ASSERT_TRUE((*object)->init(**client, 1, EntityMode::Slave));
            auto releaseObject = make_scope_exit([&] {
                if ((*object)->in_world())
                    EXPECT_TRUE((*object)->uninit());
            });
            TileEntity& tile = **object;
            auto damaged = tile.damage_tiles({}, {}, {TileDamageType::Blockish, 1.0f});
            ASSERT_TRUE(damaged) << damaged.error().what();
            ASSERT_FALSE(*damaged);
            auto updated = (*object)->update(0, 0);
            ASSERT_TRUE(updated) << updated.error().what();

            struct ObjectEventSink : EffectEventSink {
                StringList labels;
                std::expected<void, StarException> add_particle(Particle&& particle) override {
                    auto submitted = EffectEventSink::add_particle(std::move(particle));
                    if (submitted)
                        labels.push_back(std::move(particle.string));
                    return submitted;
                }
            } sink;
            if (failure) {
                sink.failAt = failure;
                ASSERT_FALSE((*object)->collect_render_events(sink));
                ASSERT_EQ(sink.accepted.size(), *failure);
                auto const particleIndex = sink.particles.size();
                auto const audioIndex = sink.sounds.size();
                auto const rejectedParticle = sink.rejectedParticle;
                auto const rejectedAudio = sink.rejectedAudio;
                sink.failAt = failure;
                ASSERT_FALSE((*object)->collect_render_events(sink));
                ASSERT_EQ(sink.accepted.size(), *failure);
                EXPECT_EQ(sink.rejectedParticle, rejectedParticle);
                EXPECT_EQ(sink.rejectedAudio, rejectedAudio);
                ASSERT_TRUE((*object)->collect_render_events(sink));
                if (rejectedParticle) {
                    ASSERT_LT(particleIndex, sink.particles.size());
                    EXPECT_EQ(sink.particles[particleIndex], *rejectedParticle);
                } else {
                    ASSERT_TRUE(rejectedAudio);
                    ASSERT_LT(audioIndex, sink.sounds.size());
                    EXPECT_EQ(sink.sounds[audioIndex], rejectedAudio);
                }
            } else {
                auto result = (*object)->collect_render_events(sink);
                ASSERT_TRUE(result) << result.error().what();
            }
            ASSERT_EQ(sink.accepted, "ppaaappppaa");
            EXPECT_EQ(sink.labels, (StringList{"configured-a", "configured-b", "animator-a",
                                               "animator-b", "scripted-a", "scripted-b"}));
            ASSERT_TRUE((*object)->collect_render_events(sink));
            ASSERT_EQ(sink.accepted, "ppaaappppaa");
            auto nextRng = game.random().next_u64();
            List<SoundFingerprint> sounds;
            for (auto const& sound : sink.sounds) {
                auto time = sound->current_time();
                ASSERT_TRUE(time) << time.error().what();
                sounds.emplace_back(sound->loops(), sound->range_multiplier(), sound->position(),
                                    *time);
            }
            EXPECT_EQ(sink.sounds[0]->range_multiplier(), 4.0f);
            EXPECT_EQ(sink.sounds[1]->range_multiplier(), 2.0f);
            EXPECT_EQ(sink.sounds[2]->range_multiplier(), 3.0f);
            if (!failure) {
                baselineParticles = sink.particles;
                baselineSounds = std::move(sounds);
                baselineRng = nextRng;
            } else {
                EXPECT_EQ(sink.particles, baselineParticles);
                EXPECT_EQ(sounds, baselineSounds);
                EXPECT_EQ(nextRng, baselineRng);
            }
            Mixer mixer(game.logger(), 8000, 1);
            ASSERT_EQ(sink.sounds[0]->loops(), -1);
            ASSERT_TRUE(mixer.play(sink.sounds[0]));
            ASSERT_TRUE((*object)->uninit());
            std::array<std::int16_t, 8> output{};
            ASSERT_TRUE(mixer.read(output, output.size()));
            EXPECT_TRUE(sink.sounds[0]->finished());
        }
    });

const GameTestRegistration EFFECT_AUDIO_REPAIR(
    "EffectSourceTest", "BadEntriesDoNotBlockSiblingsOrReplayAfterRepair", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(fixture, *directory,
                                     {{"sample.particle",
                                       R"({"kind":"sample","definition":{"type":"ember"}})"},
                                      {"broken.wav", "invalid audio"},
                                      {"burst.effectsource", R"({
      "kind":"Burst","definition":{"duration":1,"particles":[["sample"]],
      "start":{"particles":[["sample",false,"absent","sample"]]},
      "sounds":[["/loop.wav","/broken.wav",{"resource":false},"/loop.wav"]],
      "stop":{"particles":false,"sounds":"/loop.wav"}}})"}});
        ASSERT_TRUE(root) << root.error().what();
        auto emitter = EffectEmitter::create(**root);
        ASSERT_TRUE(emitter);
        EffectEventSink sink;
        ASSERT_TRUE((*emitter)->collect_render_events(sink));
        (*emitter)->set_source_position("hand", {2, 3});
        (*emitter)->add_effect_sources("hand", {"Burst"});
        ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
        {
            auto assets = (*root)->assets();
            ASSERT_TRUE(assets);
            AssetReferenceScope caller((*assets)->origin("/sample.particle"));
            class Probe final : public LogSink {
            public:
                std::expected<void, StarException> log(std::string_view text, LogLevel) override {
                    if (text.contains("/broken.wav") && text.contains("/burst.effectsource"))
                        attributed = true;
                    return {};
                }
                std::atomic<bool> attributed = false;
            };
            auto probe = std::make_shared<Probe>();
            probe->set_level(LogLevel::Debug);
            (*root)->logger().add_sink(probe);
            sink.failAt = 3;
            auto failed = (*emitter)->collect_render_events(sink);
            (*root)->logger().remove_sink(probe);
            ASSERT_FALSE(failed);
            EXPECT_TRUE(failed.error().what().contains("Rejected audio"));
            EXPECT_TRUE(probe->attributed.load());
        }
        ASSERT_EQ(sink.accepted, "ppa");
        (*emitter)->set_source_position("hand", {12, 13});
        (*emitter)->add_effect_sources("hand", {"BURST"});
        ASSERT_TRUE((*emitter)->tick(2, EntityMode::Master));
        auto wave = std::bit_cast<std::array<char, PCM_TEST_WAVE.size()>>(PCM_TEST_WAVE);
        ASSERT_TRUE(File::write_file(std::span<char const>(wave),
                                     File::relative_to(*directory, "assets/broken.wav")));
        ASSERT_TRUE((*root)->hot_reload());
        auto resumed = (*emitter)->collect_render_events(sink);
        ASSERT_TRUE(resumed) << resumed.error().what();
        EXPECT_EQ(sink.accepted, "ppaap");
        EXPECT_EQ(sink.particles, (List<Vec2F>{{2, 3}, {2, 3}, {12, 13}}));
        ASSERT_EQ(sink.sounds.size(), 2u);
        EXPECT_EQ(sink.sounds[1], sink.rejectedAudio);
        for (auto const& sound : sink.sounds)
            EXPECT_EQ(sound->position(), Vec2F(2, 3));
        for (int i = 0; i < 2; ++i) {
            ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
            ASSERT_TRUE((*emitter)->collect_render_events(sink));
        }
        EXPECT_EQ(sink.accepted, "ppaapa");
        (*emitter)->add_effect_sources("hand", {"Burst"});
        ASSERT_TRUE((*emitter)->tick(0, EntityMode::Master));
        ASSERT_TRUE((*emitter)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "ppaapappaaa");
    });
