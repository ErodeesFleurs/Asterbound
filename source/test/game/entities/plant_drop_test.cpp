import star.json;
import star.json_codec;
import star.id_map;
import star.string;
import star.game_types;
import star.io_device;
import std;
import star.set;
import star.ordered_map;
import star.casting;
import star.list;
import star.random;
import star.color;
import star.hash;
import star.image;
import star.buffer;
import star.map;
import star.ref_ptr;
import star.logging;
import star.world_geometry;
import star.entity;
import star.entity_map;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.particle;
import star.world_parameters;
import star.world_tiles;
import star.item_descriptor;
import star.tile_entity;
import star.plant;
import star.plant_drop;
import star.plant_database;
import star.world_storage;
import star.world_services;
import star.world;
import star.entity_rendering;
import star.entity_rendering_types;
import star.mixer;
import star.world_server;
import star.world_template;
import star.root;
import star.image_metadata_database;
import star.particle_database;
import star.game_test;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.material_types;
import star.material_database;
import star.item;
import star.item_database;
import star.item_drop;
import star.rect;
import star.object;
import star.object_database;
import star.format;
import star.game_timers;

#include "gtest/gtest.h"

import star.test_world_server;

using namespace Star;

namespace {

struct PlantEffectSink : NullRenderCallback {
    std::expected<void, StarException> add_particle(Particle&& particle) override {
        if (rejectAt == accepted.size()) {
            rejectAt.reset();
            rejectedParticle = particle.position;
            return std::unexpected(JsonException("Reject plant particle"));
        }
        accepted += 'p';
        particles.push_back(particle.position);
        return {};
    }

    std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance> audio) override {
        if (rejectAt == accepted.size()) {
            rejectAt.reset();
            rejectedAudio = std::move(audio);
            return std::unexpected(JsonException("Reject plant sound"));
        }
        accepted += 'a';
        sounds.push_back(std::move(audio));
        return {};
    }

    std::optional<std::size_t> rejectAt;
    std::optional<Vec2F> rejectedParticle;
    std::shared_ptr<AudioInstance> rejectedAudio;
    std::string accepted;
    List<Vec2F> particles;
    List<std::shared_ptr<AudioInstance>> sounds;
};

Plant::PlantPiece plant_drop_piece(String image = "/items/materials/dirt.png") {
    Plant::PlantPiece piece;
    piece.image = std::move(image);
    piece.kind = Plant::Stem;
    piece.structuralSegment = true;
    piece.spaces.add({0, 0});
    return piece;
}

Json plant_test_sounds() {
    return JsonArray{JsonObject{{"file", "/sfx/interface/voice_on.ogg"}}};
}

Json plant_test_particles(float density) {
    return JsonObject{{"density", density}, {"options", JsonArray{JsonObject{{"type", "ember"}}}}};
}

Json plant_test_store(Vec2I tile, String const& image, Json const& effects) {
    return JsonObject{{"tilePosition", json_from_vec2i(tile)},
                      {"ceiling", false},
                      {"ephemeral", false},
                      {"fallsWhenDead", false},
                      {"descriptions", JsonObject{{"description", "standing test"}}},
                      {"stemDropConfig", effects},
                      {"foliageDropConfig", JsonObject{}},
                      {"saplingDropConfig", JsonObject{}},
                      {"tileDamageParameters",
                       JsonObject{{"damageFactors", JsonObject{}}, {"damageRecovery", 0}}},
                      {"pieces", JsonArray{JsonObject{{"image", image},
                                                      {"offset", JsonArray{0, 0}},
                                                      {"rotationType", "dontRotate"},
                                                      {"rotationOffset", 0},
                                                      {"structuralSegment", true},
                                                      {"kind", static_cast<int>(Plant::Stem)},
                                                      {"segmentIdx", 0},
                                                      {"flip", false}}}}};
}

const GameTestRegistration PLANT_ITEM_DELIVERY(
    "PlantDrop", "RetriesSecondNativeItemPublicationAndPreservesSaplingAndRng",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = plant_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        ASSERT_TRUE((*root)->content().get<ItemDatabase>());
        ASSERT_TRUE((*root)->content().get<ImageMetadataDatabase>());
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        Vec2F origin(1024, 1024);
        Json config =
            JsonObject{{"drops",
                        JsonArray{JsonArray{JsonObject{{"item", "dirtmaterial"}, {"count", 7}},
                                            JsonObject{{"item", "sapling"}, {"count", 2}}}}},
                       {"sounds", JsonObject{{"breakTree", plant_test_sounds()},
                                             {"hitGround", plant_test_sounds()}}}};
        // Vanilla's builder treats the empty string as a named foliage in Lua.
        // Use its stock stem/foliage pair, but distinguish both authored hue shifts.
        Json saplingConfig = JsonObject{{"stemName", "pineytree"},
                                        {"stemHueShift", 12},
                                        {"foliageName", "pinefoliage"},
                                        {"foliageHueShift", 31}};
        std::array<Vec2F, 2> baselinePositions;
        std::uint64_t baselineRng = 0;
        for (bool rejectSecond : {false, true}) {
            auto ids = limit_entity_ids(world, 500, 502);
            auto drop = PlantDrop::create(**root, {plant_drop_piece()}, origin, {}, "plant test",
                                          true, config, {}, saplingConfig, true, 0);
            ASSERT_TRUE(drop) << drop.error().what();
            ASSERT_TRUE(world.add_entity(*drop, 500));
            if (rejectSecond) {
                auto filler = PlantDrop::create(**root, {plant_drop_piece()}, origin, {}, "filler",
                                                true, {}, {}, {}, false, 0);
                ASSERT_TRUE(filler);
                ASSERT_TRUE(world.add_entity(*filler, 502));
            }
            (*root)->random().seed(0x5a5011);
            auto landed = (*drop)->update(5001.0f, 1);
            if (rejectSecond) {
                ASSERT_FALSE(landed);
                EXPECT_EQ((*drop)->should_destroy(), false);
                auto rejectedStore = (*drop)->net_store();
                auto rejectedState = (*drop)->snapshot_net_state();
                ASSERT_TRUE(rejectedStore && rejectedState);
                auto observed = PlantDrop::create(**root, *rejectedStore);
                ASSERT_TRUE(observed);
                ASSERT_TRUE((*observed)->read_net_state(rejectedState->first));
                EXPECT_EQ((*observed)->should_destroy(), false);
                // The first drop is present while the second still owns its retry slot.
                ASSERT_TRUE(as<ItemDrop>(world.entity(501)));
                ASSERT_TRUE(world.remove_entity(502, false));
                ASSERT_TRUE((*drop)->update(1.0f / 60, 2));
            } else {
                ASSERT_TRUE(landed) << landed.error().what();
            }
            EXPECT_EQ((*drop)->should_destroy(), true);
            ASSERT_TRUE((*drop)->update(1.0f / 60, 3));
            ASSERT_EQ(world.entity_ids().size(), 3u);
            auto dirt = as<ItemDrop>(world.entity(501));
            auto sapling = as<ItemDrop>(world.entity(502));
            ASSERT_TRUE(dirt && dirt->item() && sapling && sapling->item());
            auto dirtItem = dirt->item()->descriptor();
            auto saplingItem = sapling->item()->descriptor();
            EXPECT_EQ(dirtItem.name(), String("dirtmaterial"));
            EXPECT_EQ(dirtItem.count(), 7u);
            EXPECT_EQ(saplingItem.name(), String("sapling"));
            EXPECT_EQ(saplingItem.count(), 2u);
            EXPECT_EQ(saplingItem.parameters().get<String>("stemName"), String("pineytree"));
            EXPECT_EQ(saplingItem.parameters().get<String>("foliageName"), String("pinefoliage"));
            EXPECT_EQ(saplingItem.parameters().get<std::int64_t>("stemHueShift"), 12);
            EXPECT_EQ(saplingItem.parameters().get<std::int64_t>("foliageHueShift"), 31);
            std::array positions{dirt->position(), sapling->position()};
            auto nextRng = (*root)->random().next_u64();
            if (rejectSecond) {
                EXPECT_EQ(positions, baselinePositions);
                EXPECT_EQ(nextRng, baselineRng);
            } else {
                baselinePositions = positions;
                baselineRng = nextRng;
            }

            auto store = (*drop)->net_store();
            auto state = (*drop)->snapshot_net_state();
            ASSERT_TRUE(store && state);
            auto replica = PlantDrop::create(**root, *store);
            ASSERT_TRUE(replica);
            ASSERT_TRUE((*replica)->read_net_state(state->first));
            PlantEffectSink sink;
            ASSERT_TRUE((*replica)->collect_render_events(sink));
            EXPECT_TRUE(sink.accepted.empty()) << "late join replayed a completed event";
        }

        Json invalid = JsonObject{
            {"drops", JsonArray{JsonArray{JsonObject{{"item", "sapling"}, {"count", -1}}}}}};
        auto negative = PlantDrop::create(**root, {plant_drop_piece()}, origin, {}, "negative",
                                          true, invalid, {}, {}, true, 0);
        ASSERT_TRUE(negative);
        ASSERT_TRUE(world.add_entity(*negative));
        auto rejected = (*negative)->update(5001, 1);
        ASSERT_FALSE(rejected);
        EXPECT_NE(std::string_view(rejected.error().what()).find("negative"),
                  std::string_view::npos);
        EXPECT_EQ((*negative)->should_destroy(), false);
        EXPECT_EQ(world.entity_ids().size(), 1u);
    });

const GameTestRegistration PLANT_EFFECT_DELIVERY(
    "PlantDrop", "FallingAndStandingEffectsRetryOnlyRejectedOutput", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = plant_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        ASSERT_TRUE((*root)->content().get<ParticleDatabase>());
        ASSERT_TRUE((*root)->content().get<ImageMetadataDatabase>());
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });

        Vec2I tile(1024, 1024);
        String image = "/items/materials/dirt.png";
        Json bursts =
            JsonObject{{"particles", JsonObject{{"breakTree", plant_test_particles(0.5f)},
                                                {"damageTree", plant_test_particles(2.0f)}}},
                       {"sounds", JsonObject{{"breakTree", plant_test_sounds()},
                                             {"damageTree", plant_test_sounds()}}}};
        Json standingStore = plant_test_store(tile, image, bursts);

        for (bool standing : {false, true}) {
            std::string baselineTrace;
            List<Vec2F> baselineParticles;
            std::uint64_t baselineRng = 0;
            for (auto rejectAt :
                 std::array<std::optional<std::size_t>, 3>{std::nullopt, standing ? 1u : 2u,
                                                           standing ? 2u : 1u}) {
                std::shared_ptr<Entity> entity;
                if (standing) {
                    auto plant = Plant::create(**root, standingStore);
                    ASSERT_TRUE(plant) << plant.error().what();
                    ASSERT_TRUE((*plant)->init(world, 500, EntityMode::Master));
                    ASSERT_TRUE(
                        (*plant)->damage_tiles({tile}, Vec2F(tile),
                                               TileDamage{TileDamageType::Blockish, 0.25f}));
                    entity = std::move(*plant);
                } else {
                    auto drop =
                        PlantDrop::create(**root, {plant_drop_piece(image)}, Vec2F(tile), {},
                                          "falling test", true, bursts, bursts, {}, true, 0);
                    ASSERT_TRUE(drop);
                    entity = std::move(*drop);
                }
                (*root)->random().seed(0x115011);
                PlantEffectSink sink;
                sink.rejectAt = rejectAt;
                auto collected = entity->collect_render_events(sink);
                if (rejectAt) {
                    ASSERT_FALSE(collected);
                    ASSERT_EQ(sink.accepted.size(), *rejectAt);
                    auto particleIndex = sink.particles.size();
                    auto audioIndex = sink.sounds.size();
                    ASSERT_TRUE(entity->collect_render_events(sink));
                    if (sink.rejectedParticle) {
                        ASSERT_LT(particleIndex, sink.particles.size());
                        EXPECT_EQ(sink.particles[particleIndex], *sink.rejectedParticle);
                    } else {
                        ASSERT_TRUE(sink.rejectedAudio);
                        ASSERT_LT(audioIndex, sink.sounds.size());
                        EXPECT_EQ(sink.sounds[audioIndex], sink.rejectedAudio);
                    }
                } else {
                    ASSERT_TRUE(collected) << collected.error().what();
                }
                auto nextRng = (*root)->random().next_u64();
                if (rejectAt) {
                    EXPECT_EQ(sink.accepted, baselineTrace);
                    EXPECT_EQ(sink.particles, baselineParticles);
                    EXPECT_EQ(nextRng, baselineRng);
                } else {
                    ASSERT_TRUE(sink.accepted.starts_with(standing ? "ppa" : "aapp"));
                    baselineTrace = sink.accepted;
                    baselineParticles = sink.particles;
                    baselineRng = nextRng;
                }
                ASSERT_TRUE(entity->collect_render_events(sink));
                EXPECT_EQ(sink.accepted, baselineTrace);
                if (standing)
                    ASSERT_TRUE(entity->uninit());
            }
        }
    });

const GameTestRegistration PLANT_BAD_EVENTS(
    "PlantDrop", "MalformedEffectsDrainWithoutLosingDetachedSiblings", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = plant_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        ASSERT_TRUE((*root)->content().get<ParticleDatabase>());
        ASSERT_TRUE((*root)->content().get<ImageMetadataDatabase>());
        auto created = create_scheduling_world(**root);
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        Vec2I tile(1024, 1024);
        String image = "/items/materials/dirt.png";

        Json unknown = JsonArray{"unknown-plant-particle"};
        Json badSound = JsonArray{JsonObject{{"file", false}}};
        auto checkDamage = [&](Json particles, Json sounds, std::string_view expected) {
            Json config = JsonObject{{"particles", JsonObject{{"damageTree", particles}}},
                                     {"sounds", JsonObject{{"damageTree", sounds}}}};
            auto plant = Plant::create(**root, plant_test_store(tile, image, config));
            ASSERT_TRUE(plant) << plant.error().what();
            ASSERT_TRUE((*plant)->init(world, 500, EntityMode::Master));
            ASSERT_TRUE((*plant)->damage_tiles({tile}, Vec2F(tile),
                                               TileDamage{TileDamageType::Blockish, 0.25f}));
            PlantEffectSink sink;
            sink.rejectAt = 0;
            ASSERT_FALSE((*plant)->collect_render_events(sink));
            ASSERT_TRUE((*plant)->has_pending_render_events());
            ASSERT_TRUE((*plant)->uninit());
            auto resumed = (*plant)->collect_render_events(sink);
            ASSERT_TRUE(resumed) << resumed.error().what();
            EXPECT_EQ(sink.accepted, expected);
            EXPECT_FALSE((*plant)->has_pending_render_events());
            ASSERT_TRUE((*plant)->collect_render_events(sink));
            EXPECT_EQ(sink.accepted, expected);
        };
        checkDamage(JsonObject{{"options", false}}, plant_test_sounds(), "a");
        checkDamage(JsonObject{{"options", unknown}, {"density", 1000}}, plant_test_sounds(), "a");
        checkDamage(plant_test_particles(2), badSound, "pp");

        // Break and impact each have one broken sound and one broken piece.
        // A rejected healthy particle must resume after retirement, before impact.
        Json stem = JsonObject{
            {"sounds", JsonObject{{"breakTree", badSound}, {"hitGround", plant_test_sounds()}}},
            {"particles",
             JsonObject{{"breakTree", JsonObject{{"options", unknown}, {"density", 0.0001f}}},
                        {"hitGround", plant_test_particles(100)}}}};
        Json foliage = JsonObject{
            {"sounds", JsonObject{{"breakTree", plant_test_sounds()}, {"hitGround", false}}},
            {"particles", JsonObject{{"breakTree", plant_test_particles(100)},
                                      {"hitGround", plant_test_particles(0)}}}};
        auto leaf = plant_drop_piece(image);
        leaf.kind = Plant::Foliage;
        leaf.structuralSegment = false;
        auto drop = PlantDrop::create(**root, {plant_drop_piece(image), leaf}, Vec2F(tile), {},
                                      "retired", true, stem, foliage, {}, true, 0);
        ASSERT_TRUE(drop) << drop.error().what();
        ASSERT_TRUE((*drop)->init(world, 501, EntityMode::Master));
        ASSERT_TRUE((*drop)->update(5001, 1));
        (*root)->random().seed(0x115011);
        PlantEffectSink sink;
        sink.rejectAt = 1;
        ASSERT_FALSE((*drop)->collect_render_events(sink));
        ASSERT_EQ(sink.accepted, "a");
        ASSERT_TRUE(sink.rejectedParticle);
        ASSERT_TRUE((*drop)->has_pending_render_events());
        ASSERT_TRUE((*drop)->uninit());
        auto resumed = (*drop)->collect_render_events(sink);
        ASSERT_TRUE(resumed) << resumed.error().what();
        ASSERT_EQ(sink.accepted, "apap");
        EXPECT_EQ(sink.particles.front(), *sink.rejectedParticle);
        EXPECT_FALSE((*drop)->has_pending_render_events());
        ASSERT_TRUE((*drop)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "apap");
    });

const GameTestRegistration PLANT_PARTICLE_BUDGET(
    "PlantDrop", "SparseSamplesResumeAndTransparentOrInvalidInputsTerminate",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        constexpr unsigned WIDTH_IN_TILES = 16;
        for (bool opaqueEdge : {false, true}) {
            Image image(WIDTH_IN_TILES * TILE_PIXELS, TILE_PIXELS, PixelFormat::RGBA32);
            for (unsigned y = 0; y < TILE_PIXELS; ++y)
                for (unsigned x = 0; x < WIDTH_IN_TILES * TILE_PIXELS; ++x)
                    ASSERT_TRUE(
                        image.set(x, y,
                                  Vec4B(255, 255, 255, opaqueEdge && x < TILE_PIXELS ? 255 : 0)));
            Buffer png;
            ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
            auto name = opaqueEdge ? String("plant-sparse.png") : String("plant-transparent.png");
            ASSERT_TRUE(File::write_file(png.take_data(), File::relative_to(overlay, name)));
        }
        auto root = plant_test_root(fixture, *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        ASSERT_TRUE((*root)->content().get<ParticleDatabase>());
        ASSERT_TRUE((*root)->content().get<ImageMetadataDatabase>());

        auto createDrop = [&](String image, float density) {
            Json config =
                JsonObject{{"particles", JsonObject{{"breakTree", plant_test_particles(density)}}}};
            return PlantDrop::create(**root, {plant_drop_piece(std::move(image))}, {}, {}, "sparse",
                                     true, config, {}, {}, false, 0);
        };
        // Select a deterministic stream whose first hit cannot fit the initial tick.
        std::optional<std::uint64_t> sparseSeed;
        for (std::uint64_t seed = 0; seed < 64 && !sparseSeed; ++seed) {
            RandomSource sample(seed);
            for (std::size_t attempt = 1; attempt <= 1024; ++attempt) {
                auto x = sample.normal_float(WIDTH_IN_TILES / 8.0f, 0);
                auto y = sample.normal_float(1.0f / 8.0f, 0);
                ASSERT_TRUE(x && y);
                float tileX = WIDTH_IN_TILES / 2.0f + *x;
                float tileY = 0.5f + *y;
                if (tileX >= 0 && tileX < 1 && tileY >= 0 && tileY < 1) {
                    if (attempt > 256)
                        sparseSeed = seed;
                    break;
                }
            }
        }
        ASSERT_TRUE(sparseSeed);
        PlantEffectSink sink;
        auto sparse = createDrop("/plant-sparse.png", WIDTH_IN_TILES);
        ASSERT_TRUE(sparse);
        (*root)->random().seed(*sparseSeed);
        ASSERT_TRUE((*sparse)->collect_render_events(sink));
        EXPECT_TRUE(sink.accepted.empty());
        for (auto tick = 0; tick != 4; ++tick)
            ASSERT_TRUE((*sparse)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "p");
        auto transparent = createDrop("/plant-transparent.png", WIDTH_IN_TILES);
        ASSERT_TRUE(transparent);
        ASSERT_TRUE((*transparent)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "p");

        for (float divisor : {0.0f, -1.0f, 1.0e-20f}) {
            auto invalid = createDrop("/plant-sparse.png", divisor);
            ASSERT_TRUE(invalid);
            EXPECT_TRUE((*invalid)->collect_render_events(sink));
            EXPECT_FALSE((*invalid)->has_pending_render_events());
        }
        EXPECT_EQ(sink.accepted, "p");
    });

}  // namespace
