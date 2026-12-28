import star.json;
import star.json_extra;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.io_device;
import star.string;
import star.file;
import star.format;
import std;
import star.assets;
import star.asset_source;
import star.directory_asset_source;
import star.memory_asset_source;
import star.packed_asset_source;
import star.data_stream_devices;
import star.data_stream_extra;
import star.animated_part_set;
import star.audio;
import star.buffer;
import star.image;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.random;
import star.logging;
import star.entity;
import star.entity_rendering;
import star.entity_rendering_types;
import star.particle;
import star.set;
import star.net_compatibility;
import star.object;
import star.object_database;
import star.container_object;
import star.item;
import star.item_bag;
import star.item_descriptor;
import star.item_drop;
import star.tile_damage;
import star.tile_entity;
import star.plant;
import star.plant_database;
import star.plant_drop;
import star.universe_client;
import star.world_client;
import star.dungeon_generator;
import star.wiring;
import star.world;
import star.world_generation;
import star.world_server;
import star.net_packets;
import star.warping;
import star.game_types;
import star.drawable;
import star.image_metadata_database;
import star.color;
import star.rect;
import star.line;
import star.matrix3;
import star.algorithm;

#include "gtest/gtest.h"

import star.test_assets;

using namespace Star;

const GameTestRegistration ANIMATION_DRAWABLE_TRANSFORM(
    "AssetsTest", "AnimationImageMatchesCenteredDirectiveComposition", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();
        AssetPath const image("/humanoid/human/malebody.png?flipx");
        DirectivesGroup const border(String("?border=3;ff0000"));
        Vec2F const offset(2.25f, -7.5f);
        auto color = Color::rgba(15, 92, 173, 201);
        for (bool centered : {false, true}) {
            auto expected = Drawable::make_image(**metadata, image, 0.375f, centered, offset);
            ASSERT_TRUE(expected) << expected.error().what();
            auto applied = expected->image_part().add_directives_group(**metadata, border, true);
            ASSERT_TRUE(applied) << applied.error().what();
            expected->rotate(0.7f);
            expected->color = color;

            auto actual = Drawable::make_animation_image(**metadata, image, 0.375f, centered,
                                                         offset, border, color);
            ASSERT_TRUE(actual) << actual.error().what();
            actual->rotate(0.7f);
            EXPECT_EQ(*actual, *expected);
        }
    });

const GameTestRegistration
    METADATA_OCCUPANCY("AssetsTest", "MetadataOccupancyQueryOrderAndLimits", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        Image pattern(8, 8, PixelFormat::RGBA32);
        for (unsigned y = 0; y < 8; ++y)
            for (unsigned x = 0; x < 8; ++x)
                ASSERT_TRUE(pattern.set(x, y, Vec4B(7, 11, 3, x <= y ? 1 : 0)));
        Buffer buffer;
        ASSERT_TRUE(pattern.write_png(fixture.root().logger(), buffer));
        ASSERT_TRUE(File::write_file(buffer.span(), File::relative_to(overlay, "pattern.png")));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(overlay, "preload.config")));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.logDirectory = fixture.root_settings().logDirectory;
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root);
        AssetPath path("/pattern.png");
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets);
        auto pixels = (*assets)->image(path);
        ASSERT_TRUE(pixels) << pixels.error().what();
        ASSERT_EQ((*pixels)->size(), Vec2U(8, 8));
        for (float direction : {-1.f, 1.f}) {
            ImageMetadataDatabase database((*root)->content(), (*root)->presentation_random());
            for (float x :
                 {direction * 0.25f, direction * -0.25f, direction * 0.5f, direction * -0.5f}) {
                Vec2F position(x, -0.5f);
                for (bool flip : {false, true}) {
                    for (float limit : {-1.f, 0.f, 1.f / 64, 0.51f, 1.f, 1.25f}) {
                        List<Vec2I> expected;
                        for (int ty = -1; ty <= 0; ++ty) {
                            for (int tx = x < 0 ? -1 : 0; tx <= (x < 0 ? 0 : 1); ++tx) {
                                unsigned count = 0;
                                for (int dy = 0; dy < 8; ++dy) {
                                    for (int dx = 0; dx < 8; ++dx) {
                                        int px = static_cast<int>(std::round(tx * 8 + dx - x));
                                        int py =
                                            static_cast<int>(std::round(ty * 8 + dy - position[1]));
                                        if (px < 0 || px >= 8 || py < 0 || py >= 8)
                                            continue;
                                        auto sample = (*pixels)->get(flip ? 7 - px : px, py);
                                        ASSERT_TRUE(sample);
                                        count += (*sample)[3] != 0;
                                    }
                                }
                                if (count / 64.f >= limit)
                                    expected.emplace_back(tx, ty);
                            }
                        }
                        auto actual = database.image_spaces(path, position, limit, flip);
                        ASSERT_TRUE(actual) << actual.error().what();
                        EXPECT_EQ(*actual, expected);
                    }
                }
            }
            // At this origin the entire 8px image fits between adjacent binary32
            // positions. Exactly 36 of its 64 pixels are occupied, in one tile.
            for (float origin : {-0x1p29f, 0x1p29f}) {
                Vec2F position(origin, 0);
                List<Vec2I> expected{{static_cast<int>(origin) / 8, 0}};
                for (bool flip : {false, true}) {
                    EXPECT_EQ(database.image_spaces(path, position, 36.f / 64, flip), expected);
                    EXPECT_EQ(database.image_spaces(path, position, 37.f / 64, flip),
                              List<Vec2I>{});
                }
            }
            // Materialize incoming IEEE bytes at runtime even in finite-math builds.
            for (volatile std::uint32_t bits : {0x7fc00000u, 0x7f800000u, 0xff800000u}) {
                auto value = std::bit_cast<float>(static_cast<std::uint32_t>(bits));
                EXPECT_FALSE(database.image_spaces(path, {value, 0}, 0, false));
                EXPECT_FALSE(database.image_spaces(path, {0, value}, 0, false));
                EXPECT_FALSE(database.image_spaces(path, {}, value, false));
            }
            for (float value : {-0x1p35f, 0x1p34f})
                EXPECT_FALSE(database.image_spaces(path, {value, 0}, 0, false));
            EXPECT_TRUE(database.image_spaces(path, {-0x1p34f, 0}, 0, false));
        }
    });

const GameTestRegistration DRAWABLE_DIRECTIVES_RETRY(
    "DrawableTest", "DirectivesRetryAndUncenteredFastPath", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto framesPath = File::relative_to(overlay, "sample.frames");
        String frames(R"({"frameList":{"tile":[0,0,2,2]}})");
        auto png = png_test_bytes(fixture.root().logger());
        ASSERT_TRUE(png);
        ASSERT_TRUE(File::write_file(*png, File::relative_to(overlay, "sample.png")));
        ASSERT_TRUE(File::write_file(*png, File::relative_to(overlay, "patched.png")));
        ASSERT_TRUE(File::write_file(*png, File::relative_to(overlay, "memory-input.png")));
        ASSERT_TRUE(
            File::write_file(String("function patch(image) return image:subImage({0,0},{1,1}) end"),
                             File::relative_to(overlay, "patched.png.patch.lua")));
        ASSERT_TRUE(File::write_file(String(R"({"scripts":{"postLoad":["/generate.lua"]}})"),
                                     File::relative_to(overlay, "_metadata")));
        ASSERT_TRUE(
            File::write_file(String("assets.add('/memory.png', assets.image('/memory-input.png'))"),
                             File::relative_to(overlay, "generate.lua")));
        ASSERT_TRUE(File::write_file(frames, framesPath));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(overlay, "preload.config")));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.logDirectory = fixture.root_settings().logDirectory;
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        settings.assetsSettings.missingImage = {};
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto database = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(database);
        auto const& metadata = **database;
        for (bool baseFirst : {false, true}) {
            ImageMetadataDatabase cold((*root)->content(), (*root)->presentation_random());
            for (String const& base : StringList{"/memory.png", "/patched.png"}) {
                auto image = (*assets)->image(base);
                ASSERT_TRUE(image) << image.error().what();
                EXPECT_EQ((*image)->size(), base == "/memory.png" ? Vec2U(2, 2) : Vec2U(1, 1));
                if (baseFirst)
                    EXPECT_EQ(cold.image_size(base), (*image)->size());
                for (String const& suffix :
                     StringList{"?border=2;ffffff", "?scalenearest=0.25", "?scale=0;2",
                                "?scale=-1;2", "?scalenearest=1000000000?crop=0;0;1;1"}) {
                    AssetPath derived(base + suffix);
                    auto actual = (*assets)->image(derived);
                    ASSERT_TRUE(actual) << actual.error().what();
                    EXPECT_EQ(cold.image_size(derived), (*actual)->size());
                }
                EXPECT_EQ(cold.image_size(base), (*image)->size());
            }
        }
        for (String const& suffix :
             StringList{"?border=4294967295;ffffff", "?border=1000000000;ffffff",
                        "?scalenearest=1000000000", "?scalebicubic=1000000000?crop=0;0;1;1"}) {
            AssetPath invalid(String("/sample.png") + suffix);
            EXPECT_FALSE((*assets)->image(invalid));
            EXPECT_FALSE(metadata.image_size(invalid));
        }
        auto transform = Mat3F::translation({4, 7}) * Mat3F::scaling({2, -3});
        Drawable::ImagePart const original{"/sample.png:tile?border=1;ffffff", transform};
        Directives border("?border=2;ffffff");
        DirectivesGroup group(String("?flipx"));
        group += border;
        auto single = original, grouped = original, removed = original;

        // The primed original and each candidate must see the malformed frame table.
        ASSERT_EQ(metadata.image_size(original.image), Vec2U(4, 4));
        ASSERT_TRUE(File::write_file(String("{"), framesPath));
        ASSERT_TRUE((*root)->hot_reload());
        EXPECT_FALSE(metadata.image_size(original.image));
        EXPECT_FALSE(single.add_directives(metadata, border, true));
        EXPECT_FALSE(grouped.add_directives_group(metadata, group, true));
        EXPECT_FALSE(removed.remove_directives(metadata, true));
        EXPECT_EQ(single, original);
        EXPECT_EQ(grouped, original);
        EXPECT_EQ(removed, original);

        ASSERT_TRUE(File::write_file(frames, framesPath));
        ASSERT_TRUE((*root)->hot_reload());
        ASSERT_TRUE(single.add_directives(metadata, border, true));
        ASSERT_TRUE(grouped.add_directives_group(metadata, group, true));
        ASSERT_TRUE(removed.remove_directives(metadata, true));
        EXPECT_EQ(AssetPath::join(single.image),
                  "/sample.png:tile?border=1;ffffff?border=2;ffffff");
        EXPECT_EQ(AssetPath::join(grouped.image),
                  "/sample.png:tile?border=1;ffffff?flipx?border=2;ffffff");
        EXPECT_EQ(AssetPath::join(removed.image), "/sample.png:tile");
        EXPECT_EQ(single.transformation, transform * Mat3F::translation({-2, -2}));
        EXPECT_EQ(grouped.transformation, single.transformation);
        EXPECT_EQ(removed.transformation, transform * Mat3F::translation({1, 1}));

        Drawable::ImagePart missing{"/missing.png", transform};
        ASSERT_FALSE(metadata.image_size(missing.image));
        ASSERT_TRUE(missing.remove_directives(metadata, true));
        ASSERT_TRUE(missing.add_directives(metadata, Directives{}, true));
        ASSERT_TRUE(missing.add_directives_group(metadata, DirectivesGroup{}, true));
        ASSERT_TRUE(missing.add_directives(metadata, border));
        ASSERT_TRUE(missing.add_directives_group(metadata, missing.image.directives));
        EXPECT_EQ(AssetPath::join(missing.image), "/missing.png?border=2;ffffff?border=2;ffffff");
        ASSERT_TRUE(missing.remove_directives(metadata));
        EXPECT_EQ(AssetPath::join(missing.image), "/missing.png");
        EXPECT_EQ(missing.transformation, transform);
    });

const GameTestRegistration
    DRAWABLE_GRADIENT_WIRE("DrawableTest", "GradientJsonAndLegacyWire", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata);
        auto solid =
            Drawable::make_line({{1, 2}, {-3, 4}}, 2.5f, Color::rgba(87, 220, 255, 204), {8, -9});
        solid.fullbright = true;
        auto legacyJson = solid.to_json();
        ASSERT_TRUE(legacyJson);
        EXPECT_EQ(legacyJson->contains("endColor"), false);
        EXPECT_EQ(Drawable::create(**metadata, *legacyJson), solid);
        auto gradient = solid;
        gradient.line_part().endColor = Color::rgba(87, 220, 255, 0);
        auto json = gradient.to_json();
        ASSERT_TRUE(json);
        EXPECT_EQ(json->get("endColor"), json_from_color(*gradient.line_part().endColor));
        EXPECT_EQ(Drawable::create(**metadata, *json), gradient);
        auto invalid = json->set("endColor", JsonArray{});
        ASSERT_TRUE(invalid);
        EXPECT_FALSE(Drawable::create(**metadata, *invalid));

        // Independent legacy packet: tag 1, endpoints, width, position, start RGBA, fullbright.
        DataStreamBuffer legacy;
        ASSERT_TRUE(legacy << std::uint8_t{1} << Vec2F(1, 2) << Vec2F(-3, 4) << 2.5f << Vec2F(8, -9)
                           << solid.color.to_rgba_f() << true);
        auto wire = DataStreamBuffer::serialize(gradient);
        ASSERT_TRUE(wire);
        EXPECT_EQ(*wire, legacy.data());
        ASSERT_TRUE(DataStreamBuffer::deserialize(gradient, legacy.span()));
        EXPECT_EQ(gradient, solid);
    });

const GameTestRegistration PLANT_GENERATION_LEGACY_ORDER(
    "PlantGenerationTest", "LegacyOrderAndIndependentRandomStreams", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto rootResult = effect_test_root(fixture, *directory, {});
        ASSERT_TRUE(rootResult) << rootResult.error().what();
        auto& root = **rootResult;
        auto png = png_test_bytes(root.logger());
        ASSERT_TRUE(png) << png.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        for (auto const& file : {"a.png", "b.png", "c.png", "front.png", "back.png"})
            ASSERT_TRUE(
                File::write_file(*png, File::relative_to(overlay, String(std::string_view(file)))));
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto metadata = root.content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();

        JsonObject stems, leaves;
        for (auto const& key : {String("c"), String("a"), String("b")}) {
            stems[key] = JsonObject{
                {"image", Star::format("{}.png", key)},
                {"attachment", JsonObject{{"bx", 1}, {"by", 2}, {"x", 4}, {"y", 8}, {"h", 16}}},
            };
            leaves[key] = JsonObject{
                {"image", Json(key == "b" ? std::string_view{} : std::string_view("front.png"))},
                {"backimage", "back.png"},
                {"attachment", JsonObject{{"bx", 4}, {"by", -2}}},
            };
        }
        TreeVariant variant;
        variant.stemName = "fixed-stem";
        variant.foliageName = "fixed-foliage";
        variant.stemDirectory = variant.foliageDirectory = "/";
        variant.stemHueShift = 12.0f;
        variant.foliageHueShift = 24.0f;
        variant.ephemeral = true;
        variant.stemSettings = JsonObject{
            {"base", stems},  {"middle", stems},    {"branch", stems},
            {"crown", stems}, {"middleMinSize", 3}, {"middleMaxSize", 6},
        };
        variant.foliageSettings = JsonObject{
            {"baseLeaves", leaves},
            {"trunkLeaves", leaves},
            {"branchLeaves", leaves},
            {"crownLeaves", leaves},
        };

        // Model the old ordered keys() sampling and attachment rules independently
        // of the plant's cached candidate/leaf pools.
        constexpr std::uint64_t ROOT_SEED = 0x54524545;
        constexpr std::uint64_t TREE_SEED = 0x4c454146;
        auto keys = stems.keys();
        for (bool ceiling : {false, true}) {
            for (bool hasLeaves : {false, true}) {
                auto config = variant;
                config.ceiling = ceiling;
                if (!hasLeaves) {
                    config.foliageName = {};
                    config.foliageSettings = JsonObject{};
                }
                root.random().seed(ROOT_SEED);
                RandomSource wind(ROOT_SEED), local(TREE_SEED);
                float initialPhase = wind.uniform_float() * 0.5f;
                auto phase = [&] { return wind.uniform_float() + initialPhase; };
                auto pick = [&]() -> String const& {
                    return keys[local.uniform_uint(keys.size() - 1)];
                };
                List<Plant::PlantPiece> expected;
                int segment = 0;
                auto emit = [&](String const& image, Vec2F offset, bool structural,
                                Plant::PlantPieceKind kind, float z, Plant::RotationType rotation,
                                float rotationPhase) {
                    auto& piece = expected.emplace_back();
                    piece.image =
                        Star::format("/{}?hueshift={}", image, kind == Plant::Stem ? 12.0f : 24.0f);
                    piece.offset = offset;
                    piece.segmentIdx = segment;
                    piece.structuralSegment = structural;
                    piece.kind = kind;
                    piece.zLevel = z;
                    piece.rotationType = ceiling ? Plant::DontRotate : rotation;
                    piece.rotationOffset = rotationPhase;
                };
                auto emitLeaves = [&](String const& key, Vec2F offset, Plant::RotationType rotation,
                                      std::optional<float> shared = {}) {
                    if (!hasLeaves)
                        return;
                    offset += Vec2F(0.5f, -0.25f);
                    if (key != "b")
                        emit("front.png", offset, false, Plant::Foliage, 3.0f, rotation,
                             shared ? *shared : phase());
                    emit("back.png", offset, false, Plant::Foliage, -1.0f, rotation,
                         shared ? *shared : phase());
                };
                auto emitStem = [&](String const& key, Vec2F offset, bool structural, float z,
                                    Plant::RotationType rotation, float rotationPhase) {
                    emit(Star::format("{}.png", key), offset, structural, Plant::Stem, z, rotation,
                         rotationPhase);
                };
                auto const& base = pick();
                Vec2F offset(0.125f, ceiling ? 0.75f : 0.25f);
                emitStem(base, offset, true, 0.0f, Plant::DontRotate, phase());
                emitLeaves(base, offset, Plant::RotateLeaves);
                offset += Vec2F(0.5f, 1.0f);
                float branchY = offset.y();
                int height = static_cast<int>(3 + local.uniform_uint(3));
                ++segment;
                for (int i = 0; i < height; ++i, ++segment) {
                    auto const& stem = pick();
                    offset += Vec2F(0.125f, 0.25f);
                    emitStem(stem, offset, true, 1.0f, Plant::DontRotate, phase());
                    emitLeaves(stem, offset, Plant::RotateLeaves);
                    offset += Vec2F(0.5f, 1.0f);
                    while (offset.y() >= branchY) {
                        auto const& branch = pick();
                        if (offset.y() < branchY + 1.0f)
                            break;
                        if (!local.uniform_uint(2 + i)) {
                            branchY += 2.0 / static_cast<float>(1 + local.uniform_uint(4));
                            continue;
                        }
                        auto branchOffset = Vec2F(offset.x() + 0.125f, branchY + 0.25f);
                        auto branchPhase = phase();
                        emitStem(branch, branchOffset, false, 0.0f, Plant::RotateBranch,
                                 branchPhase);
                        branchY += 2.0f;
                        emitLeaves(branch, branchOffset, Plant::RotateLeaves, branchPhase);
                    }
                }
                auto const& crown = pick();
                offset += Vec2F(0.125f, 0.25f);
                auto crownPhase = phase();
                emitStem(crown, offset, false, 0.0f, Plant::RotateCrownBranch, crownPhase);
                emitLeaves(crown, offset, Plant::RotateCrownLeaves, crownPhase);
                std::sort(expected.begin(), expected.end(),
                          [](auto const& a, auto const& b) { return a.zLevel < b.zLevel; });
                struct DrawSink final : NullRenderCallback {
                    List<Drawable> drawables;
                    std::expected<void, StarException>
                    add_drawable(Drawable drawable, EntityRenderLayer layer) override {
                        EXPECT_EQ(layer, RENDER_LAYER_PLANT);
                        drawables.push_back(std::move(drawable));
                        return {};
                    }
                };

                auto plant = Plant::create(root, config, TREE_SEED);
                ASSERT_TRUE(plant) << plant.error().what();
                auto pieces = (*plant)->pieces();
                ASSERT_EQ(pieces.size(), expected.size());
                for (std::size_t i = 0; i < pieces.size(); ++i) {
                    SCOPED_TRACE(i);
                    EXPECT_EQ(pieces[i].image, expected[i].image);
                    EXPECT_EQ(pieces[i].offset, expected[i].offset);
                    EXPECT_EQ(pieces[i].segmentIdx, expected[i].segmentIdx);
                    EXPECT_EQ(pieces[i].structuralSegment, expected[i].structuralSegment);
                    EXPECT_EQ(pieces[i].kind, expected[i].kind);
                    EXPECT_EQ(pieces[i].zLevel, expected[i].zLevel);
                    EXPECT_EQ(pieces[i].rotationType, expected[i].rotationType);
                    EXPECT_EQ(pieces[i].rotationOffset, expected[i].rotationOffset);
                }
                ASSERT_TRUE((*plant)->set_tile_position(Vec2I(11, 5)));
                DrawSink firstFrame, repeatedFrame;
                ASSERT_TRUE((*plant)->render(firstFrame));
                ASSERT_TRUE((*plant)->render(repeatedFrame));
                ASSERT_EQ(firstFrame.drawables.size(), pieces.size());
                EXPECT_EQ(firstFrame.drawables, repeatedFrame.drawables);
                for (std::size_t i = 0; i < pieces.size(); ++i) {
                    auto const& piece = pieces[i];
                    auto drawable = Drawable::make_image(**metadata, piece.imagePath,
                                                         1.0f / TILE_PIXELS, false, piece.offset);
                    ASSERT_TRUE(drawable) << drawable.error().what();
                    auto size = Vec2F(piece.imageSize) / TILE_PIXELS;
                    if (piece.rotationType == Plant::RotateCrownBranch ||
                        piece.rotationType == Plant::RotateCrownLeaves) {
                        drawable->rotate(0.0f, piece.offset + Vec2F(size.x() / 2.0f, 0));
                        drawable->translate(Vec2F(0, -0.40f));
                    } else if (piece.rotationType != Plant::DontRotate) {
                        drawable->rotate(0.0f, piece.offset + size / 2.0f);
                    }
                    drawable->translate(Vec2F(11, 5));
                    EXPECT_EQ(firstFrame.drawables[i], *drawable);
                }
                EXPECT_EQ(root.random().next_u64(), wind.next_u64());
                EXPECT_TRUE((*plant)->ephemeral());
                EXPECT_EQ((*plant)->primary_root(), Vec2I(0, ceiling ? 1 : -1));
                auto stored = (*plant)->disk_store();
                ASSERT_TRUE(stored) << stored.error().what();
                auto sapling = stored->get("saplingDropConfig");
                ASSERT_TRUE(sapling);
                EXPECT_EQ(*sapling, (Json(JsonObject{
                                        {"stemName", config.stemName},
                                        {"foliageName", config.foliageName},
                                        {"stemHueShift", config.stemHueShift},
                                        {"foliageHueShift", config.foliageHueShift},
                                    })));
            }
        }

        root.random().seed(ROOT_SEED);
        GrassVariant grass;
        grass.directory = "/";
        grass.images = {"a.png", "c.png"};
        grass.ceiling = true;
        RandomSource grassOracle(TREE_SEED);
        auto grassImage = grass.images[grassOracle.uniform_uint(grass.images.size() - 1)];
        auto grassPlant = Plant::create(root, grass, TREE_SEED);
        ASSERT_TRUE(grassPlant) << grassPlant.error().what();
        auto grassPieces = (*grassPlant)->pieces();
        ASSERT_EQ(grassPieces.size(), 1u);
        EXPECT_EQ(grassPieces.front().image, Star::format("/{}?hueshift=0", grassImage));
        EXPECT_EQ(grassPieces.front().offset, Vec2F(0.0f, 0.75f));
        EXPECT_TRUE(grassPieces.front().structuralSegment);

        BushVariant bush;
        bush.directory = "/";
        bush.shapes = {{"a.png", {"back.png", "front.png"}}, {"b.png", {"front.png", "back.png"}}};
        bush.ceiling = true;
        RandomSource bushOracle(TREE_SEED);
        auto const& shape = bush.shapes[bushOracle.uniform_uint(bush.shapes.size() - 1)];
        auto bushPlant = Plant::create(root, bush, TREE_SEED);
        ASSERT_TRUE(bushPlant) << bushPlant.error().what();
        auto bushPieces = (*bushPlant)->pieces();
        ASSERT_EQ(bushPieces.size(), 2u);
        EXPECT_EQ(bushPieces.front().image, Star::format("/{}?hueshift=0", shape.image));
        EXPECT_EQ(bushPieces.front().offset, Vec2F(0.0f, 0.75f));
        auto const& mod = shape.mods[bushOracle.uniform_uint(shape.mods.size() - 1)];
        EXPECT_EQ(bushPieces.back().image, Star::format("/{}?hueshift=0", mod));
        EXPECT_EQ(bushPieces.back().offset, bushPieces.front().offset);
        EXPECT_FALSE(bushPieces.back().structuralSegment);
        for (auto& shape : bush.shapes)
            shape.mods.clear();
        auto bareBush = Plant::create(root, bush, TREE_SEED);
        ASSERT_TRUE(bareBush) << bareBush.error().what();
        EXPECT_EQ((*bareBush)->pieces().size(), 1u);
        EXPECT_EQ(root.random().next_u64(), RandomSource(ROOT_SEED).next_u64());

        auto malformed = variant;
        auto invalidHeight =
            variant.stemSettings.set("middleMaxSize", std::numeric_limits<std::int64_t>::max());
        ASSERT_TRUE(invalidHeight);
        malformed.stemSettings = *invalidHeight;
        EXPECT_FALSE(Plant::create(root, malformed, TREE_SEED));
        for (double height : {0.0, -1.0, 1.0e-12}) {
            auto invalidBranch =
                variant.stemSettings
                    .set("branch",
                         JsonObject{
                             {"bad", JsonObject{{"image", "a.png"},
                                                {"attachment",
                                                 JsonObject{{"h", height}, {"bx", 0}, {"by", 0}}}}},
                         });
            ASSERT_TRUE(invalidBranch);
            malformed.stemSettings = *invalidBranch;
            EXPECT_FALSE(Plant::create(root, malformed, TREE_SEED));
        }
    });

const GameTestRegistration PLANT_DIAGNOSTIC_ORIGINS(
    "EntityDiagnostic", "PlantDefinitionsAndSerializedPieces", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto isolated = effect_test_root(
            fixture, *directory,
            {{"_metadata", R"({"name":"plant-diagnostic-source"})"},
             {"probe.modularstem", R"({
                "name":"diagnostic-stem","description":"Display text",
                "base":{"base":{"image":"/items/materials/dirt.png",
                                "attachment":{"bx":0,"by":0,"x":0,"y":8}}},
                "middle":{},"middleMinSize":0,"middleMaxSize":0
             })"},
             {"probe.modularfoliage", R"({"name":"diagnostic-leaves"})"},
             {"probe.grass",
              R"({"name":"diagnostic-grass","images":["/items/materials/dirt.png"]})"},
             {"probe.bush", R"({"name":"diagnostic-bush","ceiling":false,
                "shapes":[{"base":"/items/materials/dirt.png","mods":{"red":[""]}}]})"}},
            true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto catalog = root.content().get<PlantDatabase>();
        ASSERT_TRUE(catalog) << catalog.error().what();
        auto snapshot = [](Entity const& entity) {
            auto error = with_entity_context(EntityException("failed", false), entity, "render");
            return error.diagnostic_summary()->entity;
        };
        auto grass = (*catalog)->build_grass_variant("diagnostic-grass", 0);
        ASSERT_TRUE(grass) << grass.error().what();
        auto grassPlant = Plant::create(root, *grass, 1);
        ASSERT_TRUE(grassPlant) << grassPlant.error().what();
        auto grassDetail = snapshot(**grassPlant);
        ASSERT_TRUE(grassDetail);
        EXPECT_EQ(grassDetail->name, "diagnostic-grass");
        EXPECT_EQ(grassDetail->configPath, "/probe.grass");

        auto bush = (*catalog)->build_bush_variant("diagnostic-bush", 0, "red", 0);
        ASSERT_TRUE(bush) << bush.error().what();
        auto bushPlant = Plant::create(root, *bush, 1);
        ASSERT_TRUE(bushPlant) << bushPlant.error().what();
        auto bushDetail = snapshot(**bushPlant);
        ASSERT_TRUE(bushDetail);
        EXPECT_EQ(bushDetail->name, "diagnostic-bush");
        EXPECT_EQ(bushDetail->configPath, "/probe.bush");
        using Field = std::pair<std::string, std::string>;
        EXPECT_TRUE(std::ranges::contains(bushDetail->fields, Field{"Bush mod", "red"}));

        auto tree = (*catalog)->build_tree_variant("diagnostic-stem", 12, "diagnostic-leaves", 0);
        ASSERT_TRUE(tree) << tree.error().what();
        auto plant = Plant::create(root, *tree, 1);
        ASSERT_TRUE(plant) << plant.error().what();
        auto treeDetail = snapshot(**plant);
        ASSERT_TRUE(treeDetail);
        EXPECT_EQ(treeDetail->name, "diagnostic-stem");
        EXPECT_EQ(treeDetail->configPath, "/probe.modularstem");
        EXPECT_NE(treeDetail->configProvider.find("plant-diagnostic-source"), std::string::npos);

        // The same stem still exists, but saved pieces do not prove its provenance.
        auto stored = (*plant)->disk_store();
        ASSERT_TRUE(stored) << stored.error().what();
        auto restored = Plant::create(root, *stored);
        ASSERT_TRUE(restored) << restored.error().what();
        auto sapling = stored->get("saplingDropConfig");
        ASSERT_TRUE(sapling);
        auto drop = PlantDrop::create(root, (*plant)->pieces(), {}, {}, "Display text", false, {},
                                      {}, *sapling, true, 0);
        ASSERT_TRUE(drop) << drop.error().what();
        auto wire = (*drop)->net_store();
        ASSERT_TRUE(wire) << wire.error().what();
        auto replica = PlantDrop::create(root, *wire);
        ASSERT_TRUE(replica) << replica.error().what();
        for (auto const& detail : {snapshot(**restored), snapshot(**replica)}) {
            ASSERT_TRUE(detail);
            EXPECT_EQ(detail->name, "diagnostic-stem");
            EXPECT_TRUE(
                std::ranges::contains(detail->fields, Field{"Foliage", "diagnostic-leaves"}));
            EXPECT_TRUE(detail->configPath.empty());
            EXPECT_TRUE(detail->configProvider.empty());
            EXPECT_EQ(detail->imagePath, "/items/materials/dirt.png");
            EXPECT_FALSE(detail->imageProvider.empty());
        }
    });

const GameTestRegistration OBJECT_CURSOR_PREVIEW_RANDOM_ISOLATION(
    "AssetsTest", "ObjectCursorPreviewColdAndWarmCachesPreserveGameplayRandom",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        auto isolatedRoot = Root::create(std::move(settings));
        ASSERT_TRUE(isolatedRoot) << isolatedRoot.error().what();
        auto& root = **isolatedRoot;
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto files = (*assets)->scan_extension("object");
        ASSERT_TRUE(files) << files.error().what();
        String objectName;
        for (auto const& path : files->get()) {
            auto config = (*assets)->json(path.string());
            ASSERT_TRUE(config) << config.error().what();
            auto flickering = config->contains("flickerPeriod");
            ASSERT_TRUE(flickering);
            if (*flickering) {
                auto name = config->get<String>("objectName");
                ASSERT_TRUE(name);
                objectName = std::move(*name);
                break;
            }
        }
        ASSERT_FALSE(objectName.empty())
            << "The installed assets must supply a flickering object for this regression";
        SCOPED_TRACE(objectName.utf8());

        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        (*world)->set_spawning_enabled(false);
        Vec2I const position(1024, 1024);
        ASSERT_TRUE(
            (*world)->generate_region(RectI::with_size(position - Vec2I(64, 64), Vec2I(128, 128))));

        // There is no UniverseServer or world thread. Finish world/database setup
        // before seeding, and use a fresh database so the first preview really
        // parses the installed config, including its randomized light flicker.
        for (auto direction : {Direction::Left, Direction::Right}) {
            auto database = root.content().construct<ObjectDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            constexpr std::uint64_t SEED = 0x435552534f525052;
            root.random().seed(SEED);
            RandomSource untouchedGameplay(SEED);
            auto cold = (*database)->cursor_hint_drawables(**world, objectName, position, direction,
                                                           JsonObject{});
            ASSERT_TRUE(cold) << cold.error().what();
            ASSERT_FALSE(cold->drawables.empty());
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64()) << "cold preview";
            auto cachedConfig = (*database)->get_config(objectName);
            ASSERT_TRUE(cachedConfig) << cachedConfig.error().what();
            ASSERT_TRUE((*cachedConfig)->lightFlickering);
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64())
                << "warm config lookup";
            auto warm = (*database)->cursor_hint_drawables(**world, objectName, position, direction,
                                                           JsonObject{});
            ASSERT_TRUE(warm) << warm.error().what();
            EXPECT_EQ(warm->drawables, cold->drawables);
            EXPECT_EQ(warm->placeable, cold->placeable);
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64()) << "warm preview";
        }
    });

const GameTestRegistration OBJECT_EFFECTIVE_ORIENTATION(
    "ObjectDatabase", "CustomOrientationsDrivePlacementPreviewAndEntity", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto isolated = effect_test_root(
            fixture, *directory,
            {{"orientation-effective-open.object", R"({
        "objectName":"orientation-effective-open", "orientations":[
          {"image":"orientation-effective.png","imagePosition":[8,0],"direction":"left"},
          {"image":"orientation-effective.png","imagePosition":[24,0],"direction":"left","anchors":["background"]}
        ]
      })"},
             {"orientation-effective-blocked.object", R"({
        "objectName":"orientation-effective-blocked", "soundEffect":"/absent-object-loop.wav",
        "orientations":[
          {"image":"orientation-effective.png","imagePosition":[8,0],"direction":"left","anchors":["background"]},
          {"image":"orientation-effective.png","imagePosition":[24,0],"direction":"left","anchors":["background"]}
        ]
      })"},
             {"orientation-effective.animation",
              R"({"frames":"orientation-effective.png","variants":4,"frameNumber":1})"}},
            true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto database = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Vec2I position(64, 64);
        constexpr auto DIRECTION = Direction::Left;
        String open = "orientation-effective-open";
        String blocked = "orientation-effective-blocked";
        EXPECT_EQ((*database)->can_place_object(**world, position, open), true);
        EXPECT_EQ((*database)->can_place_object(**world, position, blocked), false);

        Json reject = JsonObject{
            {"customOrientations", JsonArray{JsonObject{{"anchors", JsonArray{"background"}}}}}};
        EXPECT_EQ((*database)->can_place_object(**world, position, open, reject), false);
        auto rejected =
            (*database)->create_for_placement(**world, open, position, DIRECTION, reject);
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_FALSE(*rejected);
        auto preview =
            (*database)->cursor_hint_drawables(**world, open, position, DIRECTION, reject);
        ASSERT_TRUE(preview) << preview.error().what();
        EXPECT_FALSE(preview->placeable);
        ASSERT_EQ(preview->drawables.size(), 1u);
        EXPECT_EQ(preview->drawables.front().position,
                  Vec2F(position) + Vec2F(3, 0));  // Database: last affinity.
        auto unplaced = (*database)->create_object(open, reject);
        ASSERT_TRUE(unplaced) << unplaced.error().what();
        auto hint = (*unplaced)->cursor_hint_drawables();
        ASSERT_TRUE(hint) << hint.error().what();
        ASSERT_EQ(hint->size(), 1u);
        EXPECT_EQ(hint->front().position, Vec2F(1, 0));  // Unplaced entity: first affinity.
        ASSERT_TRUE(hint->front().image_part().image.referrer);
        EXPECT_EQ(hint->front().image_part().image.referrer->path,
                  "/orientation-effective-open.object");
        Json replacement =
            JsonObject{{"customOrientations", JsonArray{JsonObject{{"image", "runtime.png"}}}}};
        auto custom = (*database)->create_object(open, replacement);
        ASSERT_TRUE(custom) << custom.error().what();
        auto customHint = (*custom)->cursor_hint_drawables();
        ASSERT_TRUE(customHint) << customHint.error().what();
        ASSERT_EQ(customHint->size(), 1u);
        EXPECT_FALSE(customHint->front().image_part().image.referrer);

        auto permit = Json::parse(R"({"customOrientations":[{},{
    "anchors":null, "spaces":[[1,0],[2,0]],
    "particleEmitter":{"emissionRate":1,"particle":{"type":"animated","animation":"orientation-effective.animation"}}
  }]})");
        ASSERT_TRUE(permit);
        constexpr std::uint64_t SEED = 0x6f7269656e746174;
        root.random().seed(SEED);
        RandomSource unchanged(SEED);
        EXPECT_EQ((*database)->can_place_object(**world, position, blocked, *permit), true);
        auto permitted =
            (*database)->cursor_hint_drawables(**world, blocked, position, DIRECTION, *permit);
        ASSERT_TRUE(permitted) << permitted.error().what();
        EXPECT_TRUE(permitted->placeable);
        ASSERT_EQ(permitted->drawables.size(), 1u);
        EXPECT_EQ(permitted->drawables.front().position, Vec2F(position) + Vec2F(3, 0));
        auto const& image = permitted->drawables.front().image_part().image;
        ASSERT_TRUE(image.referrer);
        EXPECT_EQ(image.referrer->path, "/orientation-effective-blocked.object");
        EXPECT_EQ(root.random().next_u64(), unchanged.next_u64())
            << "Selecting an orientation must not sample its particle variant";

        auto placed =
            (*database)->create_for_placement(**world, blocked, position, DIRECTION, *permit);
        ASSERT_TRUE(placed) << placed.error().what();
        ASSERT_TRUE(*placed);
        ASSERT_TRUE((*placed)->init(**world, 1, EntityMode::Master));
        auto detach = make_scope_exit([&] { EXPECT_TRUE((*placed)->uninit()); });
        List<Vec2I> occupied{{1, 0}, {2, 0}};
        EXPECT_EQ((*placed)->spaces(), occupied);
        ASSERT_TRUE((*placed)->set_tile_position(position + Vec2I(2, 0)));
        EXPECT_EQ((*placed)->spaces(), occupied);
        auto entityHint = (*placed)->cursor_hint_drawables();
        ASSERT_TRUE(entityHint) << entityHint.error().what();
        ASSERT_EQ(entityHint->size(), 1u);
        EXPECT_EQ(entityHint->front().position, Vec2F(3, 0));
        class LoopWarnings final : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view text, LogLevel level) override {
                if (level == LogLevel::Warn && text.contains("Skipping object ambient sound") &&
                    text.contains("/absent-object-loop.wav")) {
                    ++count;
                    message = text;
                }
                return {};
            }
            unsigned count = 0;
            std::string message;
        };
        auto warnings = std::make_shared<LoopWarnings>();
        warnings->set_level(LogLevel::Warn);
        root.logger().add_sink(warnings);
        auto removeSink = make_scope_exit([&] { root.logger().remove_sink(warnings); });
        EffectEventSink sink;
        ASSERT_TRUE((*placed)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "p");
        ASSERT_TRUE((*placed)->update(1.1f, 1));
        ASSERT_TRUE((*placed)->collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "pp");
        EXPECT_EQ(warnings->count, 1u);
        EXPECT_TRUE(warnings->message.contains("/orientation-effective-blocked.object"));
        EXPECT_TRUE(warnings->message.contains((*directory).utf8()));
    });

const GameTestRegistration OBJECT_DUNGEON_WIRING(
    "ObjectDatabase", "DungeonPlacementKeepsWrappedNodeIndicesAndLiveOrientations",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto isolated = effect_test_root(fixture, *directory, {{"dungeon-relay.object", R"({
          "objectName":"dungeon-relay","hasObjectItem":false,
          "orientations":[
            {"imageLayers":[],"direction":"left","spaces":[[0,0]]},
            {"imageLayers":[],"direction":"right","spaces":[[0,0],[1,0]]}
          ]
        })"}},
                                         true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto created = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region({{120, 60}, {136, 68}}));
        world.set_tile_protection_enabled(false);

        DungeonGeneratorWorld facade(world, false);
        dungeon::DungeonGeneratorWriter writer(root, facade, {}, {});
        Json const node = JsonArray{0, 1};
        writer.place_object({-3, 64}, "dungeon-relay", Direction::Right,
                            JsonObject{{"outputNodes", JsonArray{node, node}}});
        writer.place_object({1, 64}, "dungeon-relay", Direction::Left,
                            JsonObject{{"inputNodes", JsonArray{node}}});
        writer.request_wire({-3, 65}, "relay", false);
        writer.request_wire({1, 65}, "relay", false);
        writer.finish_part();
        auto flushed = writer.flush();
        ASSERT_TRUE(flushed) << flushed.error().what();
        auto outputs = world.at_tile<Object>({125, 64});
        auto inputs = world.at_tile<Object>({1, 64});
        ASSERT_TRUE(outputs && outputs->size() == 1);
        ASSERT_TRUE(inputs && inputs->size() == 1);
        EXPECT_EQ(outputs->front()->spaces(), (List<Vec2I>{{0, 0}, {1, 0}}));
        auto sources = inputs->front()->connections_for_node({WireDirection::Input, 0});
        ASSERT_TRUE(sources) << sources.error().what();
        EXPECT_EQ(*sources, (List<WireConnection>{{{125, 64}, 0}, {{125, 64}, 1}}));
        for (std::size_t i = 0; i < 2; ++i) {
            auto target = outputs->front()->connections_for_node({WireDirection::Output, i});
            ASSERT_TRUE(target) << target.error().what();
            EXPECT_EQ(*target, (List<WireConnection>{{{1, 64}, 0}}));
        }

        // General callers may hold a placement and change its facing before registration.
        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects);
        auto staged =
            (*objects)->create_for_placement(world, "dungeon-relay", {4, 64}, Direction::Right);
        ASSERT_TRUE(staged && *staged);
        (*staged)->set_direction(Direction::Left);
        ASSERT_TRUE(world.add_entity(*staged));
        EXPECT_EQ((*staged)->spaces(), (List<Vec2I>{{0, 0}}));
    });

const GameTestRegistration OBJECT_PLACEHOLDER_RECOVERY(
    "ObjectDatabase", "RestoresMissingModObjectFromSavedPlaceholder", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "mod");
        if (!fixture.check(bool(File::create_directory(overlay)), "create object mod directory"))
            return;
        if (!fixture.check(File::write_file(String(R"({"name":"object_recovery_fixture"})"),
                                            File::relative_to(overlay, "_metadata")) &&
                               File::write_file(String(R"({
        "objectName":"object-recovery-probe",
        "hasObjectItem":false,
        "orientations":[{"imageLayers":[]}]
      })"),
                                                File::relative_to(overlay, "recovery.object")),
                           "write the object mod"))
            return;

        auto openRoot = [&](bool withMod) {
            auto settings = fixture.root_settings();
            if (withMod)
                settings.assetSources.push_back(overlay);
            settings.storageDirectory = File::relative_to(*directory, "storage");
            settings.runtimeConfigFile = {};
            settings.logDirectory = {};
            settings.logFile = {};
            settings.includeUGC = false;
            return Root::create(std::move(settings));
        };
        String const objectName = "object-recovery-probe";
        String const placeholderName = "perfectlygenericitem";
        Vec2I const position(37, 91);
        Json originalStore;
        {
            auto root = openRoot(true);
            if (!fixture.check(bool(root),
                               root ? "open root with the object mod" : root.error().what()))
                return;
            auto database = (*root)->content().get<ObjectDatabase>();
            if (!fixture.check(bool(database),
                               database ? "load object catalog" : database.error().what()))
                return;
            auto object =
                (*database)->create_object(objectName, JsonObject{{"shortdescription",
                                                                   "Recovery fixture instance"}});
            if (!fixture.check(bool(object),
                               object ? "instantiate the mod object" : object.error().what()))
                return;
            (*object)->set_unique_id(String("object-recovery-identity"));
            (*object)->set_direction(Direction::Right);
            if (!fixture.check(bool((*object)->set_tile_position(position)),
                               "set original object position"))
                return;
            auto saved = (*object)->disk_store();
            if (!fixture.check(bool(saved),
                               saved ? "save the original object" : saved.error().what()))
                return;
            originalStore = std::move(*saved);
        }

        Json placeholderStore;
        {
            auto root = openRoot(false);
            if (!fixture.check(bool(root),
                               root ? "open root without the object mod" : root.error().what()))
                return;
            auto database = (*root)->content().get<ObjectDatabase>();
            if (!fixture.check(bool(database), database ? "load object catalog without the mod"
                                                        : database.error().what()))
                return;
            if (!fixture.check(!(*database)->is_object(objectName),
                               "the original object asset is absent"))
                return;
            auto placeholder = (*database)->disk_load_object(originalStore);
            if (!fixture.check(bool(placeholder), placeholder
                                                      ? "load missing object as a placeholder"
                                                      : placeholder.error().what()))
                return;
            if (!fixture.check((*placeholder)->config()->name == placeholderName,
                               "missing object loads as a PGI"))
                return;
            auto saved = (*placeholder)->disk_store();
            if (!fixture.check(bool(saved), saved ? "save the placeholder" : saved.error().what()))
                return;
            placeholderStore = std::move(*saved);
            auto parameters = placeholderStore.get("parameters");
            if (!fixture.check(parameters &&
                                   parameters->get("genericItemStorage") == originalStore &&
                                   placeholderStore.contains("genericItemStorage") == false,
                               "the placeholder stores the complete original save only inside "
                               "parameters"))
                return;

            for (bool explicitNull : {false, true}) {
                JsonObject pgiParameters;
                if (explicitNull)
                    pgiParameters["genericItemStorage"] = Json();
                auto generic =
                    (*database)->create_object(placeholderName, std::move(pgiParameters));
                if (!fixture.check(generic && (*generic)->set_tile_position(position),
                                   "prepare a PGI with saved position"))
                    return;
                auto genericStore = (*generic)->disk_store();
                if (!fixture.check(bool(genericStore), "save the PGI"))
                    return;
                auto loaded = (*database)->disk_load_object(*genericStore);
                if (!fixture.check(loaded &&
                                       ((*loaded)->tile_position() == position) != explicitNull,
                                   explicitNull
                                       ? "a null payload takes the fallback path, not the ordinary "
                                         "PGI load"
                                       : "a PGI without a payload loads its own stored state"))
                    return;
            }
        }

        auto root = openRoot(true);
        if (!fixture.check(bool(root),
                           root ? "reopen root with the restored mod" : root.error().what()))
            return;
        auto database = (*root)->content().get<ObjectDatabase>();
        if (!fixture.check(bool(database), database ? "load object catalog with the restored mod"
                                                    : database.error().what()))
            return;
        auto restored = (*database)->disk_load_object(placeholderStore);
        if (!fixture.check(bool(restored),
                           restored ? "restore the saved placeholder" : restored.error().what()))
            return;
        if (!fixture.check((*restored)->config()->name == objectName,
                           "restore the mod object rather than the PGI"))
            return;
        fixture.check((*restored)->disk_store() == originalStore,
                      "restore the original object's complete state and parameters");
    });

const GameTestRegistration CONTAINER_SOUND_FAILURE(
    "ObjectRenderTest", "InvalidOpeningSoundStillAllowsClosingAndSinkRetry", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(fixture, *directory, {}, true);
        ASSERT_TRUE(root) << root.error().what();
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(**root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto objects = (*root)->content().get<ObjectDatabase>();
        ASSERT_TRUE(objects);
        for (Json pool : {Json(false), Json(JsonArray{}), Json(JsonArray{false}),
                          Json(JsonArray{"/missing.wav"})}) {
            auto object =
                (*objects)->create_object("woodenchest",
                                          JsonObject{{"scripts", JsonArray{}},
                                                     {"openFrameIndex", 1},
                                                     {"frameCooldown", 0},
                                                     {"openSounds", pool},
                                                     {"closeSounds", JsonArray{"/loop.wav"}}});
            ASSERT_TRUE(object) << object.error().what();
            auto chest = as<ContainerObject>(*object);
            ASSERT_TRUE(chest);
            ASSERT_TRUE(chest->set_tile_position({32, 32}));
            ASSERT_TRUE(chest->init(**world, 1, EntityMode::Master));
            auto uninit = make_scope_exit([&] { EXPECT_TRUE(chest->uninit()); });
            EffectEventSink sink;
            ASSERT_TRUE(chest->container_open());
            ASSERT_TRUE(chest->collect_render_events(sink));
            EXPECT_TRUE(sink.accepted.empty());
            ASSERT_TRUE(chest->container_close());
            sink.failAt = 0;
            ASSERT_FALSE(chest->collect_render_events(sink));
            ASSERT_TRUE(chest->collect_render_events(sink));
            ASSERT_TRUE(chest->collect_render_events(sink));
            EXPECT_EQ(sink.accepted, "a");
        }
    });

const GameTestRegistration OBJECT_TREASURE_CONSUMERS(
    "ObjectTreasureConsumers", "ContainerFillAndDropPrecedence", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto isolated =
            effect_test_root(fixture, *directory, {{"object-treasure-probe.treasurepools", R"({
            "objectTreasureProbe": [[0, {"fill": [{"item": "bandage"}], "poolRounds": 0}]]
        })"}},
                             true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();

        for (bool hasPool : {true, false}) {
            auto object =
                (*objects)->create_object("woodenchest",
                                          JsonObject{{"scripts", JsonArray{}},
                                                     {"slotCount", 3},
                                                     {"initialItems",
                                                      JsonArray{"plantfibre", "plantfibre"}},
                                                     {"treasureSeed", 123},
                                                     {"treasurePools",
                                                      hasPool ? JsonArray{"objectTreasureProbe"}
                                                              : JsonArray{}}});
            ASSERT_TRUE(object) << object.error().what();
            auto chest = as<ContainerObject>(*object);
            ASSERT_TRUE(chest);
            ASSERT_TRUE(chest->set_tile_position({32, 32}));
            auto initialized = chest->init(**world, 1, EntityMode::Master);
            auto uninit = make_scope_exit([&] {
                if (chest->in_world())
                    EXPECT_TRUE(chest->uninit());
            });
            if (hasPool) {
                ASSERT_TRUE(initialized) << initialized.error().what();
            } else {
                ASSERT_FALSE(initialized);
                EXPECT_TRUE(initialized.error().is<JsonException>());
                EXPECT_FALSE(chest->in_world());
            }
            auto const& slots = chest->item_bag()->items();
            ASSERT_EQ(slots.size(), 3u);
            ASSERT_TRUE(slots[0]);
            EXPECT_EQ(slots[0]->name(), String("plantfibre"));
            EXPECT_EQ(slots[0]->count(), 2u);
            if (hasPool) {
                ASSERT_TRUE(slots[1]);
                EXPECT_EQ(slots[1]->name(), String("bandage"));
            } else {
                EXPECT_FALSE(slots[1]);
            }
            EXPECT_FALSE(slots[2]);
        }

        auto chair = (*objects)->get_config("woodenchair");
        auto breakItem = ItemDescriptor::create("dirtmaterial", 1);
        auto smashItem = ItemDescriptor::create("copperore", 1);
        ASSERT_TRUE(chair && breakItem && smashItem);
        auto config = std::make_shared<ObjectConfig>(**chair);
        ASSERT_TRUE(config->hasObjectItem);
        config->breakDropOptions = {{*breakItem}};
        config->smashDropOptions = {{*smashItem}};
        auto checkDrops = [&](std::string_view test, bool smash, Json breakPool, Json smashPool,
                              StringList const& expected) {
            SCOPED_TRACE(test);
            auto object = Object::create(root, config,
                                         JsonObject{{"scripts", JsonArray{}},
                                                    {"smashOnBreak", false},
                                                    {"breakDropPool", std::move(breakPool)},
                                                    {"smashDropPool", std::move(smashPool)}});
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->set_tile_position({32, 32}));
            ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
            auto uninit = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
            auto removeDrops = make_scope_exit([&] {
                for (auto id : (*world)->entity_ids())
                    EXPECT_TRUE((*world)->remove_entity(id, false));
            });
            ASSERT_TRUE((*object)->break_object(smash));
            ASSERT_TRUE((*object)->destroy(std::nullopt));
            StringList actual;
            for (auto id : (*world)->entity_ids()) {
                auto drop = as<ItemDrop>((*world)->entity(id));
                ASSERT_TRUE(drop && drop->item());
                actual.push_back(drop->item()->name());
            }
            EXPECT_EQ(actual, expected);
        };
        checkDrops("break options", false, "", 42, {"dirtmaterial"});
        checkDrops("smash options", true, 42, "", {"copperore"});
        checkDrops("break pool overrides options", false, "objectTreasureProbe", 42, {"bandage"});
        checkDrops("smash pool overrides options", true, 42, "objectTreasureProbe", {"bandage"});
        checkDrops("malformed selected pool does not fall through", false, 42, "", {});
        checkDrops("missing selected pool does not fall through", true, "", "missingObjectProbe",
                   {});
        config->breakDropOptions = {List<ItemDescriptor>{}};
        checkDrops("empty option group suppresses fallback", false, "", "", {});
        config->breakDropOptions.clear();
        config->smashDropOptions.clear();
        checkDrops("break fallback", false, "", "", {"woodenchair"});
        checkDrops("smash has no fallback", true, "", "", {});
    });

const GameTestRegistration OBJECT_OPTIONAL_LISTS(
    "ObjectDatabase", "OptionalListsDistinguishMissingFromNull", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto object = [](String name, String fields) {
            return Star::format(R"({{"objectName":"{}","orientations":[{{"imageLayers":[]}}]{}}})",
                                name, fields);
        };
        auto isolated = effect_test_root(
            fixture, *directory,
            {{"absent.object", object("list-absent", "")},
             {"present.object",
              object(
                  "list-present",
                  R"(,"colonyTags":["b","a"],"scripts":["one.lua","/two.lua"],"animationScripts":["anim.lua"])")},
             {"null-tags.object", object("list-null-tags", R"(,"colonyTags":null)")},
             {"null-scripts.object", object("list-null-scripts", R"(,"scripts":null)")},
             {"null-animation.object",
              object("list-null-animation", R"(,"animationScripts":null)")}},
            true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto database = (*isolated)->content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto absent = (*database)->get_config("list-absent");
        ASSERT_TRUE(absent) << absent.error().what();
        EXPECT_TRUE((*absent)->colonyTags.empty());
        EXPECT_TRUE((*absent)->scripts.empty());
        EXPECT_TRUE((*absent)->animationScripts.empty());
        auto present = (*database)->get_config("list-present");
        ASSERT_TRUE(present) << present.error().what();
        EXPECT_EQ((*present)->colonyTags, (StringList{"b", "a"}));
        EXPECT_EQ((*present)->scripts, (StringList{"/one.lua", "/two.lua"}));
        EXPECT_EQ((*present)->animationScripts, StringList{"/anim.lua"});
        for (auto const& name : std::array{String{"list-null-tags"}, String{"list-null-scripts"},
                                           String{"list-null-animation"}}) {
            auto invalid = (*database)->get_config(name);
            ASSERT_FALSE(invalid) << name.utf8();
            EXPECT_TRUE(std::string_view(invalid.error().what()).contains("JsonArray"))
                << invalid.error().what();
        }
    });

const GameTestRegistration OBJECT_CATALOG_RETRY(
    "ObjectDatabase", "ConcurrentReadersShareRetriedConfig", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto isolated = effect_test_root(fixture, *directory, {{"orientation-retry.object", R"({
      "objectName":"orientation-retry", "orientations":[{"imageLayers":[],"frames":0}]
    })"}},
                                         true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto database = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto broken = (*database)->get_config("orientation-retry");
        ASSERT_FALSE(broken);
        EXPECT_TRUE(std::string_view(broken.error().what()).contains("frames"));

        auto path = File::relative_to(*directory, "assets/orientation-retry.object");
        ASSERT_TRUE(File::write_file(String(R"({
      "objectName":"orientation-retry", "orientations":[{"imageLayers":[],"frames":3}]
    })"),
                                     path));
        ASSERT_TRUE(root.hot_reload());
        database = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();

        using Config = std::expected<std::shared_ptr<ObjectConfig>, StarException>;
        std::latch start(1);
        std::array<std::future<Config>, 8> readers;
        for (auto& reader : readers)
            reader = std::async(std::launch::async, [&] {
                start.wait();
                return (*database)->get_config("orientation-retry");
            });
        start.count_down();
        auto first = readers.front().get();
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_EQ((*first)->orientations.size(), 1u);
        EXPECT_EQ((*first)->orientations.front()->frames, 3);
        for (auto& reader : std::span(readers).subspan(1)) {
            auto result = reader.get();
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(*result, *first);
        }
        auto cached = (*database)->get_config("orientation-retry");
        ASSERT_TRUE(cached) << cached.error().what();
        EXPECT_EQ(*cached, *first);
    });

const GameTestRegistration OBJECT_MEDIA_FAILURE(
    "ObjectRenderTest", "BadEmitterAndSmashMediaPreserveSiblingsAndDrops", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto isolated = effect_test_root(fixture, *directory, {{"event-smash.object", R"({
          "objectName":"event-smash", "hasObjectItem":false,
          "orientations":[{"imageLayers":[],"spaces":[[0,0]],"anchors":[],
            "particleEmitters":[
              {"emissionRate":1,"placeInSpaces":true,"particle":{"type":"text","text":"inSpace"}},
              {"emissionRate":1,"particle":{"type":"text","text":"free"}}
            ]}],
          "smashSounds":["/missing-smash.wav"],
          "smashParticles":[
            {"particle":{"type":"text","text":"first"}},
            {"particle":"absent-smash-particle"},
            {"particle":{"type":"text","text":"invalid"},"offset":false},
            {"particle":{"type":"text","text":"last"},"count":2}
          ]
        })"}},
                                         true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects);
        EffectEventSink sink;
        {
            auto object =
                (*objects)->create_object("event-smash",
                                          JsonObject{
                                              {"customOrientations",
                                               JsonArray{JsonObject{{"spaces", JsonArray{}}}}}});
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->set_tile_position({32, 32}));
            ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
            auto uninit = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
            ASSERT_TRUE((*object)->spaces().empty());
            sink.failAt = 0;
            ASSERT_FALSE((*object)->collect_render_events(sink));
            ASSERT_TRUE((*object)->collect_render_events(sink));
            EXPECT_EQ(sink.labels, StringList{"free"});
        }

        auto config = (*objects)->get_config("event-smash");
        auto item = ItemDescriptor::create("copperore", 1);
        ASSERT_TRUE(config && item);
        auto drops = std::make_shared<ObjectConfig>(**config);
        drops->smashDropOptions = {{*item}};
        auto object = Object::create(root, drops, JsonObject{});
        ASSERT_TRUE(object);
        ASSERT_TRUE((*object)->set_tile_position({32, 32}));
        ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
        auto uninit = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
        ASSERT_TRUE((*object)->break_object(true));
        auto destroyed = (*object)->destroy(sink);
        ASSERT_TRUE(destroyed) << destroyed.error().what();
        EXPECT_EQ(sink.labels, (StringList{"free", "first", "last", "last"}));
        EXPECT_TRUE(sink.sounds.empty());
        auto ids = (*world)->entity_ids();
        ASSERT_EQ(ids.size(), 1u);
        auto drop = as<ItemDrop>((*world)->entity(*ids.begin()));
        ASSERT_TRUE(drop && drop->item());
        EXPECT_EQ(drop->item()->name(), "copperore");
        EXPECT_TRUE((*world)->remove_entity(*ids.begin(), false));
    });

const GameTestRegistration OBJECT_SIGNED_EMISSION_COOLDOWN(
    "ObjectRenderTest", "StockNegativeAndZeroSampledRatesPreserveCooldown", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto isolated = effect_test_root(fixture, *directory, {{"signed-emission-probe.object", R"({
    "objectName":"signed-emission-probe","hasObjectItem":false,"orientations":[{"imageLayers":[]}]
  })"}},
                                         true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();
        auto booster = (*objects)->get_config("boosterflamehuman");
        ASSERT_TRUE(booster) << booster.error().what();
        auto const& emitters = (*booster)->orientations.front()->particleEmitters;
        ASSERT_FALSE(emitters.empty());
        auto const rate = emitters.front().particleEmissionRate;
        auto const variance = emitters.front().particleEmissionRateVariance;
        ASSERT_EQ(rate, 0.4f);
        ASSERT_EQ(variance, 0.5f);
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });

        // Use the same RNG stream as a real emission: eleven particle variance
        // components, then one rate draw. Pick a well-bounded negative sample.
        std::uint64_t seed = 0;
        float sampledVariance = 0.0f;
        std::uint64_t nextRandom = 0;
        for (; seed < 1024; ++seed) {
            RandomSource oracle(seed);
            for (int component = 0; component < 11; ++component)
                (void)oracle.uniform_float();
            auto sample = oracle.uniform_float(-variance, variance);
            ASSERT_TRUE(sample) << sample.error().what();
            if (*sample < -0.45f) {
                sampledVariance = *sample;
                nextRandom = oracle.next_u64();
                break;
            }
        }
        ASSERT_LT(seed, 1024u);

        for (float baseRate : {rate, -sampledVariance}) {
            Json parameters = JsonObject{
                {"customOrientations",
                 JsonArray{JsonObject{{"particleEmitter",
                                       JsonObject{{"emissionRate", baseRate},
                                                  {"emissionVariance", variance},
                                                  {"particle", JsonObject{{"type", "ember"}}}}}}}}};
            auto object = (*objects)->create_object("signed-emission-probe", parameters);
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->set_tile_position({64, 64}));
            ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
            auto uninit = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
            root.random().seed(seed);
            EffectEventSink sink;
            sink.failAt = 0;
            ASSERT_FALSE((*object)->collect_render_events(sink));
            ASSERT_TRUE((*object)->collect_render_events(sink));
            ASSERT_EQ(sink.particles.size(), 1u);
            EXPECT_EQ(root.random().next_u64(), nextRandom);

            if (baseRate == rate) {
                float halfCooldown = -0.5f / (rate + sampledVariance);
                ASSERT_TRUE((*object)->update(halfCooldown, 1));
                ASSERT_TRUE((*object)->collect_render_events(sink));
                EXPECT_EQ(sink.particles.size(), 1u);
                ASSERT_TRUE((*object)->update(halfCooldown, 2));
                ASSERT_TRUE((*object)->collect_render_events(sink));
                EXPECT_EQ(sink.particles.size(), 2u);
            } else {
                // Exact cancellation historically produced an infinite cooldown, not a
                // disabled emitter or a retry every tick. Only an orientation reset re-arms it.
                ASSERT_TRUE((*object)->update(1000.0f, 1));
                ASSERT_TRUE((*object)->collect_render_events(sink));
                EXPECT_EQ(sink.particles.size(), 1u);
                ASSERT_TRUE((*object)->update_orientation());
                ASSERT_TRUE((*object)->collect_render_events(sink));
                EXPECT_EQ(sink.particles.size(), 2u);
            }
        }
    });
