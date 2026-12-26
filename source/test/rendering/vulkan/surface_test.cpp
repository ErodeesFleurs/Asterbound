#include "imgui.h"
#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.asset_path;
import star.buffer;
import star.byte_array;
import star.file;
import star.format;
import star.renderer;
import star.renderer_vulkan;
import star.logging;
import star.json;
import star.string;
import star.image;
import star.vector;
import star.rect;
import star.color;
import star.cellular_lighting;
import star.configuration;
import star.content_runtime;
import star.drawable;
import star.entity_rendering_types;
import star.game_types;
import star.material_types;
import star.poly;
import star.random;
import star.ref_ptr;
import star.root;
import star.image_metadata_database;
import star.world_camera;
import star.world_geometry;
import star.world_painter;
import star.world_render_data;
import star.world_tiles;
import star.main_thread_dispatcher;
import star.threaded_renderer;
import star.test_vulkan;

using namespace Star;
using namespace vulkan_test;

namespace {
TEST_F(VulkanRendererRegression, WorldShaderAppliesMetadataOnlyToTerrainWithoutSquaringBaseColor) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"FromSetting"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));
    Image light = Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);
    constexpr Vec2U MAP_SIZE{12, 8};

    auto draw = [&](bool enhanced, int layer, Pixel color, RgbaF material, RgbaF response,
                    bool lit = false) {
        std::vector<RgbaF> background(MAP_SIZE[0] * MAP_SIZE[1], material);
        std::vector<RgbaF> foreground(MAP_SIZE[0] * MAP_SIZE[1], material);
        std::vector<RgbaF> responses(MAP_SIZE[0] * MAP_SIZE[1], response);
        auto backgroundImage = float_image(MAP_SIZE, std::span<RgbaF const>(background));
        auto foregroundImage = float_image(MAP_SIZE, std::span<RgbaF const>(foreground));
        auto responseImage = float_image(MAP_SIZE, std::span<RgbaF const>(responses));
        checked(renderer->start_frame());
        select("world");
        checked(renderer->set_effect_texture("materialBackground", ImageView(backgroundImage)));
        checked(renderer->set_effect_texture("materialForeground", ImageView(foregroundImage)));
        checked(renderer->set_effect_texture("materialResponse", ImageView(responseImage)));
        checked(renderer->set_effect_texture("lightMap", ImageView(light)));
        checked(renderer->set_effect_parameter("surfaceMapOrigin", Vec2F(0, 0)));
        checked(renderer->set_effect_parameter("surfaceMapOffset", Vec2F(0, 0)));
        checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(8, 8)));
        checked(renderer->set_effect_parameter("surfaceWorldWidth", 128.0f));
        checked(renderer->set_effect_parameter("lightMapScale", Vec2F(8, 8)));
        checked(renderer->set_effect_parameter("lightMapOffset", Vec2F(0, 0)));
        checked(renderer->set_effect_parameter("lightMapEnabled", lit));
        checked(renderer->set_effect_parameter("lightMapMultiplier", 1.0f));
        checked(renderer->set_effect_parameter("enhancedLightingEnabled", enhanced));
        checked(renderer->set_effect_parameter("materialLayer", layer));
        renderer->render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT),
                                    Vec4B(color[0], color[1], color[2], color[3]), 1.0f));
        select("interface");
        return pixels();
    };

    RgbaF const absorbRed{0.5f, 0.0f, 0.0f, 0.0f};
    RgbaF const absorbGreen{0.0f, 0.5f, 0.0f, 0.0f};
    RgbaF const noMetadata{0.0f, 0.0f, 0.0f, -1.0f};
    RgbaF const backgroundChromatic{0.0f, 0.0f, 1.0f, 0.0f};
    RgbaF const foregroundChromatic{1.0f, 0.0f, 0.0f, 0.0f};
    Pixel const base{90, 140, 30, 255};

    // Disabled enhancement and no-metadata tiles retain the exact legacy path.
    expect_pixel(draw(false, 1, base, absorbRed, backgroundChromatic), WIDTH, 40, 32, base, 0);
    expect_pixel(draw(true, 1, base, noMetadata, backgroundChromatic), WIDTH, 40, 32, base, 0);
    // Entities and particles use layer zero and must never read terrain metadata.
    expect_pixel(draw(true, 0, base, absorbRed, backgroundChromatic), WIDTH, 40, 32, base, 0);

    // Per-channel absorption only touches its own channel when chromatic
    // transmission is enabled, for both background and foreground layers.
    auto red = draw(true, 1, {255, 255, 255, 255}, absorbRed, backgroundChromatic);
    auto green = draw(true, 1, {255, 255, 255, 255}, absorbGreen, backgroundChromatic);
    // Legacy display gain is sqrt(0.85 + 0.15 * exp(-0.5)).
    expect_pixel(red, WIDTH, 40, 32, {247, 255, 255, 255}, 1);
    expect_pixel(green, WIDTH, 40, 32, {255, 247, 255, 255}, 1);
    auto foreground = draw(true, 2, {255, 255, 255, 255}, absorbRed, foregroundChromatic);
    expect_pixel(foreground, WIDTH, 40, 32, {247, 255, 255, 255}, 1);

    // Base color is multiplied exactly once: doubling the vertex color doubles
    // the shaped result instead of quadrupling it.
    auto dim = draw(true, 1, {64, 0, 0, 255}, absorbRed, backgroundChromatic);
    auto bright = draw(true, 1, {128, 0, 0, 255}, absorbRed, backgroundChromatic);
    EXPECT_NEAR(2 * dim[32 * WIDTH + 40][0], bright[32 * WIDTH + 40][0], 2);

    // With the shipped dirt/ship-wall coefficients in bright light, dark
    // artwork must retain its color instead of turning black or milky grey.
    auto wall =
        draw(true, 2, {80, 60, 40, 255}, {1.18f, 1.52f, 1.94f, 0.38f}, {0, 0.52f, 0, 0}, true);
    expect_pixel(wall, WIDTH, 40, 32, {76, 57, 38, 255}, 1);
}

TEST_F(VulkanRendererRegression, WaterShaderGatesMapsOpticsReflectionRefractionAndWaves) {
    load_water_surface_config();
    load_water_surface_effects();
    solid("fillBefore", R"({"includeVBTextures":false,"frameBuffer":"waterScene"})");
    solid("fillSurface", R"({"includeVBTextures":false,"frameBuffer":"waterSurface"})");
    solid("fillReflection", R"({"includeVBTextures":false,"frameBuffer":"waterReflection"})");
    auto pattern = [&](char const* name, String const& target) {
        auto config = json(R"({"includeVBTextures":false})");
        config = checked(config.set("frameBuffer", target));
        effect(name, config,
               "float band = floor(uv.x * 96.0);"
               "outColor = vec4(band < 48.0 ? vec3(1, 0, 0) : vec3(0, 0, 1), 1);");
    };
    pattern("beforePattern", "waterScene");
    pattern("surfacePattern", "waterSurface");
    Image light = Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);

    auto draw = [&](Vec2U mapSize, std::vector<RgbaF> const& liquid,
                    std::vector<RgbaF> const& optics, std::vector<RgbaF> const& occlusion,
                    Vec2F origin, Vec2F offset, Pixel beforeColor, Pixel surfaceColor,
                    Pixel reflectionColor, bool patterned, float time, float refraction,
                    float shadowStrength, float reflectStrength, float specular, int emitters = 0,
                    float daylight = 1.0f) {
        checked(renderer->start_frame());
        select(patterned ? "beforePattern" : "fillBefore");
        quad(WIDTH, HEIGHT, beforeColor);
        select(patterned ? "surfacePattern" : "fillSurface");
        quad(WIDTH, HEIGHT, surfaceColor);
        select("fillReflection");
        quad(WIDTH, HEIGHT, reflectionColor);
        checked(renderer->flush());
        auto liquidImage = float_image(mapSize, std::span<RgbaF const>(liquid));
        auto opticsImage = float_image(mapSize, std::span<RgbaF const>(optics));
        auto occlusionImage = float_image(mapSize, std::span<RgbaF const>(occlusion));
        select("water");
        if (emitters > 0) {
            constexpr std::array<RgbaF, 3> LAMP{RgbaF{8.5f, 5.5f, 8.0f, 0.25f},
                                                RgbaF{1.0f, 0.15f, 0.0f, 0.0f}, RgbaF{}};
            auto image = float_image({3, 1}, LAMP);
            checked(renderer->set_effect_texture("waterEmitters", ImageView(image)));
        }
        checked(renderer->set_effect_parameter("waterEmitterCount", emitters));
        checked(renderer->set_effect_parameter("waterDaylight", daylight));
        checked(renderer->set_effect_texture("liquidMap", ImageView(liquidImage)));
        checked(renderer->set_effect_texture("liquidOptics", ImageView(opticsImage)));
        checked(renderer->set_effect_texture("occlusionMap", ImageView(occlusionImage)));
        checked(renderer->set_effect_texture("lightMap", ImageView(light)));
        checked(renderer->set_effect_parameter("surfaceMapOrigin", origin));
        checked(renderer->set_effect_parameter("surfaceMapOffset", offset));
        checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(8, 8)));
        checked(renderer->set_effect_parameter("surfaceWorldWidth", 128.0f));
        checked(renderer->set_effect_parameter("waterTime", time));
        checked(renderer->set_effect_parameter("lightMapEnabled", emitters > 0));
        checked(renderer->set_effect_parameter("lightMapScale", Vec2F(8, 8)));
        checked(renderer->set_effect_parameter("lightMapOffset", Vec2F(0, 0)));
        checked(renderer->set_effect_parameter("lightMapMultiplier", 1.0f));
        checked(renderer->set_effect_parameter("waterShadowDirection", Vec2F(0, 1)));
        checked(renderer->set_effect_parameter("waterShadowStrength", shadowStrength));
        checked(renderer->set_effect_parameter("waterReflectionStrength", reflectStrength));
        checked(renderer->set_effect_parameter("waterRefractionStrength", refraction));
        checked(renderer->set_effect_parameter("waterSpecularStrength", specular));
        quad(WIDTH, HEIGHT);
        select("interface");
        return pixels();
    };
    auto at = [](auto& map, Vec2U size, int x, int y) -> auto& {
        return map[static_cast<std::size_t>(y) * size[0] + x];
    };
    Pixel const black{0, 0, 0, 255};
    Pixel const white{255, 255, 255, 255};
    Pixel const surfaceColor{120, 60, 30, 255};

    // Outside the retained map and non-opted tiles keep the pre-water scene.
    {
        constexpr Vec2U SIZE{6, 8};
        std::vector<RgbaF> liquid(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> optics(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        for (unsigned y = 0; y != SIZE[1]; ++y)
            for (unsigned x = 0; x != SIZE[0]; ++x) {
                liquid[y * SIZE[0] + x] = RgbaF{1, 8, 1, 8};
                optics[y * SIZE[0] + x] = RgbaF{0, 0, 0, 0};
            }
        liquid[4 * SIZE[0] + 1] = RgbaF{0, 8, 2, 8};  // Different liquid.
        auto frame = draw(SIZE, liquid, optics, occlusion, {}, {}, black, surfaceColor, black,
                          false, 0, 0, 0, 1, 0);
        expect_pixel(frame, WIDTH, 12, 36, surfaceColor, 1);  // R=0 liquid tile.
        expect_pixel(frame, WIDTH, 70, 32, surfaceColor, 1);  // x tile 8 >= map width.
        expect_pixel(frame, WIDTH, 40, 32, surfaceColor, 1);

        // Partial fill: shape A=1 is the legacy centered square for a tile whose
        // lower neighbor has empty foreground and sub-full liquid. A=0 is the
        // bottom-anchored rectangle used when that lower neighbor is full or has
        // a foreground. Only the exact footprint absorbs; the rest is untouched.
        constexpr Vec2U FULL{12, 8};
        std::vector<RgbaF> fillLiquid(FULL[0] * FULL[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> fillOptics(FULL[0] * FULL[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> fillOcclusion(FULL[0] * FULL[1], RgbaF{0, 0, 0, 0});
        at(fillLiquid, FULL, 3, 3) = RgbaF{0.5f, 8, 2, 8};  // Non-opted partial below.
        at(fillOcclusion, FULL, 3, 3) = RgbaF{0, 0, 0, 1};
        at(fillLiquid, FULL, 3, 4) = RgbaF{0.2f, 5, 1, 8};
        at(fillOptics, FULL, 3, 4) = RgbaF{5, 0, 0, 0};
        at(fillOcclusion, FULL, 3, 4) = RgbaF{0, 0, 0, 1};
        at(fillLiquid, FULL, 5, 4) = RgbaF{0.2f, 5, 1, 8};
        at(fillOptics, FULL, 5, 4) = RgbaF{5, 0, 0, 0};
        at(fillOcclusion, FULL, 5, 4) = RgbaF{0, 0, 0, 0};
        auto partial = draw(FULL, fillLiquid, fillOptics, fillOcclusion, {}, {}, black, white,
                            black, false, 0, 0, 0, 0, 0);
        expect_pixel(partial, WIDTH, 24, 39, white, 0);
        EXPECT_LT(partial[36 * WIDTH + 28][0], 64);
        EXPECT_EQ(partial[36 * WIDTH + 28][1], 255);
        expect_pixel(partial, WIDTH, 40, 36, white, 0);
        EXPECT_LT(partial[32 * WIDTH + 40][0], 64);
        EXPECT_EQ(partial[32 * WIDTH + 40][1], 255);
    }

    // Per-channel Beer-Lambert absorption increases with depth and never tints
    // an independent channel. Reflection and specularity are disabled here.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> liquid(SIZE[0] * SIZE[1], RgbaF{1, 8, 1, 8});
        std::vector<RgbaF> zero(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> red(SIZE[0] * SIZE[1], RgbaF{0.5f, 0, 0, 0});
        std::vector<RgbaF> green(SIZE[0] * SIZE[1], RgbaF{0, 0.5f, 0, 0});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        auto reference =
            draw(SIZE, liquid, zero, occlusion, {}, {}, black, white, black, false, 0, 0, 0, 0, 0);
        auto redFrame =
            draw(SIZE, liquid, red, occlusion, {}, {}, black, white, black, false, 0, 0, 0, 0, 0);
        auto greenFrame =
            draw(SIZE, liquid, green, occlusion, {}, {}, black, white, black, false, 0, 0, 0, 0, 0);
        expect_pixel(reference, WIDTH, 40, 48, white, 1);
        EXPECT_LT(redFrame[48 * WIDTH + 40][0], 140);
        EXPECT_EQ(redFrame[48 * WIDTH + 40][1], 255);
        EXPECT_EQ(greenFrame[48 * WIDTH + 40][0], 255);
        EXPECT_LT(greenFrame[48 * WIDTH + 40][1], 140);
        // Row 56 is one tile below the surface, row 48 is two tiles below.
        EXPECT_GT(redFrame[56 * WIDTH + 40][0], redFrame[48 * WIDTH + 40][0]);
    }

    // A known open surface reflects only the supplied reflection target.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> known(SIZE[0] * SIZE[1], RgbaF{1, 2, 1, 2});
        // Same absorption level, but no open reflecting surface.
        std::vector<RgbaF> covered(SIZE[0] * SIZE[1], RgbaF{1, -3, 1, 2});
        std::vector<RgbaF> reflect(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 1});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        Pixel const red{255, 0, 0, 255};
        auto reflected =
            draw(SIZE, known, reflect, occlusion, {}, {}, black, black, red, false, 0, 0, 0, 1, 0);
        // Reflection fades with distance below the waterline (y=16); the
        // reflected sprite remains subordinate to the original water color.
        expect_pixel(reflected, WIDTH, 40, 15, {85, 0, 0, 255}, 2);
        expect_pixel(reflected, WIDTH, 40, 8, {47, 0, 0, 255}, 2);
        expect_pixel(reflected, WIDTH, 40, 0, {23, 0, 0, 255}, 2);
        auto noSource = draw(SIZE, known, reflect, occlusion, {}, {}, black, black, black, false, 0,
                             0, 0, 1, 0);
        expect_pixel(noSource, WIDTH, 40, 8, black, 2);
        auto sealed = draw(SIZE, covered, reflect, occlusion, {}, {}, black, black, red, false, 0,
                           0, 0, 1, 1);
        expect_pixel(sealed, WIDTH, 40, 8, black, 2);
    }

    // Refraction moves the pre-water pattern but never across a different
    // liquid type or outside the viewport.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> single(SIZE[0] * SIZE[1], RgbaF{1, 8, 1, 8});
        std::vector<RgbaF> split = single;
        for (unsigned y = 0; y != SIZE[1]; ++y)
            for (unsigned x = 6; x != SIZE[0]; ++x)
                split[y * SIZE[0] + x][2] = 2;
        std::vector<RgbaF> optics(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 1, 1, 0});
        bool moved = false, crossedType = false;
        for (float time : {0.0f, 1.0f, 2.0f}) {
            auto plain = draw(SIZE, single, optics, occlusion, {}, {}, black, black, black, true,
                              time, 0, 0, 0, 0);
            auto refracted = draw(SIZE, single, optics, occlusion, {}, {}, black, black, black,
                                  true, time, 10, 0, 0, 0);
            auto splitPlain = draw(SIZE, split, optics, occlusion, {}, {}, black, black, black,
                                   true, time, 0, 0, 0, 0);
            auto splitRefracted = draw(SIZE, split, optics, occlusion, {}, {}, black, black, black,
                                       true, time, 10, 0, 0, 0);
            for (unsigned x = 45; x <= 50; ++x) {
                moved |= plain[32 * WIDTH + x] != refracted[32 * WIDTH + x];
                crossedType |= splitPlain[32 * WIDTH + x] != splitRefracted[32 * WIDTH + x];
            }
        }
        EXPECT_TRUE(moved);
        EXPECT_FALSE(crossedType);
    }

    // Shore distance and a local occluder ray both darken the water. Without a
    // blocker the same setup keeps the original scene.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> clearLiquid(SIZE[0] * SIZE[1], RgbaF{1, 8, 1, 8});
        std::vector<RgbaF> shoreLiquid(SIZE[0] * SIZE[1], RgbaF{1, 8, 1, 0.05f});
        std::vector<RgbaF> optics(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> open(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> blocked(SIZE[0] * SIZE[1], RgbaF{1, 0, 0, 0});
        auto clear = draw(SIZE, clearLiquid, optics, open, {}, {}, black, white, black, false, 0, 0,
                          1, 0, 0);
        auto shore = draw(SIZE, shoreLiquid, optics, open, {}, {}, black, white, black, false, 0, 0,
                          1, 0, 0);
        auto occluded = draw(SIZE, clearLiquid, optics, blocked, {}, {}, black, white, black, false,
                             0, 0, 1, 0, 0);
        EXPECT_GT(clear[32 * WIDTH + 40][0], 240);
        EXPECT_LT(shore[32 * WIDTH + 40][0], clear[32 * WIDTH + 40][0]);
        EXPECT_EQ(occluded[32 * WIDTH + 40], black);

        // A straight bank on the left only intersects the outer area rays.
        // It must produce a penumbra rather than a single binary boundary.
        auto bank = open;
        for (unsigned y = 0; y < SIZE.y(); ++y)
            for (unsigned x = 0; x < 4; ++x)
                bank[y * SIZE.x() + x][0] = 1;
        auto bankFrame = draw(SIZE, clearLiquid, optics, bank, {}, {}, black, white, black, false,
                              0, 0, 1, 0, 0);
        auto bankPan = draw(SIZE, clearLiquid, optics, bank, {}, {8, 0}, black, white, black, false,
                            12, 0, 1, 0, 0);
        auto shade = [&](unsigned x) { return bankFrame[24 * WIDTH + x][0]; };
        EXPECT_LT(shade(32), shade(37));
        EXPECT_LT(shade(37), shade(46));
        EXPECT_GT(shade(32), 0);
        for (unsigned x = 31; x < 48; ++x)
            EXPECT_EQ(bankPan[24 * WIDTH + x + 8], bankFrame[24 * WIDTH + x]);
        // At night a red lamp on the right should only lose its own channels
        // to a wall between source and receiver, not to a wall behind it.
        auto lampWall = open;
        for (unsigned y = 0; y < SIZE.y(); ++y)
            lampWall[y * SIZE.x() + 7][0] = 1.0f;
        auto night = [&](auto const& cells, int count) {
            return draw(SIZE, clearLiquid, optics, cells, {}, {}, black, white, black, false, 0, 0,
                        1, 0, 0, count, 0.0f);
        };
        auto lampClear = night(open, 1);
        auto lampBlocked = night(lampWall, 1);
        auto noLamp = night(lampWall, 0);
        auto receiver = 44 * WIDTH + 44;
        EXPECT_LT(lampBlocked[receiver][0], lampClear[receiver][0]);
        EXPECT_EQ(lampBlocked[receiver][2], lampClear[receiver][2]);
        EXPECT_EQ(lampBlocked[44 * WIDTH + 76], lampClear[44 * WIDTH + 76]);
        EXPECT_EQ(noLamp[receiver], white);
    }

    // Waves advance with presentation time but stay anchored to the world
    // origin: translating both the map origin and its screen offset keeps the
    // same world point under the same wave phase.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> liquid(SIZE[0] * SIZE[1], RgbaF{1, 2, 1, 8});
        std::vector<RgbaF> optics(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 0, 1, 0});
        auto first = draw(SIZE, liquid, optics, occlusion, {}, {}, black, black, black, false, 0, 0,
                          0, 0, 3);
        auto later = draw(SIZE, liquid, optics, occlusion, {}, {}, black, black, black, false, 1, 0,
                          0, 0, 3);
        auto shifted = draw(SIZE, liquid, optics, occlusion, {1, 0}, {8, 0}, black, black, black,
                            false, 0, 0, 0, 0, 3);
        bool advanced = false, anchored = true;
        for (unsigned y = 1; y != 16; ++y)
            for (unsigned x = 8; x != WIDTH - 8; ++x) {
                advanced |= first[y * WIDTH + x] != later[y * WIDTH + x];
                anchored &= first[y * WIDTH + x] == shifted[y * WIDTH + x];
            }
        EXPECT_TRUE(advanced);
        EXPECT_TRUE(anchored);
    }
}

void write_water_bridge_assets(Logger& logger, String const& overlay) {
    write_world_painter_assets(overlay);
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    Buffer png;
    checked(Image::filled({8, 8}, Vec4B::filled(255)).write_png(logger, png));
    checked(File::write_file(png.take_data(), File::relative_to(overlay, "white.png")));
    writeAsset("bridge.material", R"({
      "materialId":1, "materialName":"bridge", "category":"test", "collisionKind":"Block",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/bridge.config", "renderParameters":{}
    })");
    writeAsset("bridge.config", R"({
      "texture":"/white.png", "representativePiece":"body", "rules":{},
      "pieces":{"body":{"textureSize":[8,8],"texturePosition":[0,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["body",[0,0]]]}]]],
      "opticalProperties":{"absorption":[2,0,0]}
    })");
}

TEST_F(VulkanRendererRegression, RainFilmKeepsPoolReflection) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_water_bridge_assets(logger, overlay);
    // Blue measures transmission; only the green backdrop can contribute a reflection.
    auto liquid = [&](int id, String const& name, String const& optics) {
        auto config = String(R"({"tickDelta":1,"texture":"/white.png","color":[0,0,180,255],
            "bottomLightMix":[255,255,255],"textureMovementFactor":0,"name":")") +
                      name + "\",\"liquidId\":" + String(std::to_string(id)) +
                      ",\"opticalProperties\":" + optics + "}";
        checked(File::write_file(config, File::relative_to(overlay, name + ".liquid")));
    };
    liquid(
        1, "water",
        R"({"absorption":[0.1,0.065,0.045],"reflectivity":0.4,"roughness":0.15,"refractionStrength":0.6})");
    liquid(
        2, "swampwater",
        R"({"absorption":[0.32,0.36,0.72],"reflectivity":0.26,"roughness":0.5,"refractionStrength":0.35})");
    liquid(
        3, "tarliquid",
        R"({"absorption":[1.8,2.1,2.0],"reflectivity":0.44,"roughness":0.35,"refractionStrength":0.05})");
    auto root = world_painter_test_root(directory, overlay);
    auto configuration = checked(root->configuration());
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("waterEffects", true));
    checked(configuration->set("waterSpecularStrength", 0.0));
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    load_water_surface_config();
    load_water_surface_effects();
    checked(renderer->set_output_settings({RenderOutputMode::Sdr, 0.0f}));

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    frame.tileMinPosition = {0, 0};
    checked(frame.tiles.set_size({128, 80}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(air);
    frame.backgroundOverlays.push_back(
        Drawable::make_poly(PolyF(RectF(-10, 0, 10, 6)), Color::rgb(0, 255, 0), {64, 32}));
    for (int x = 58; x < 70; ++x) {
        for (int y = 24; y < 32; ++y) {
            frame.tiles(x, y).liquidId = 1 + (x - 58) / 4;
            frame.tiles(x, y).liquidLevel = 255;
        }
    }
    auto& camera = painter->camera();
    camera.set_screen_size({WIDTH, HEIGHT});
    camera.set_pixel_ratio(1.0f);
    painter->set_camera_position(frame.geometry, {64, 32});
    constexpr std::array COLUMNS{60, 64, 68};
    auto draw = [&](int level) {
        for (int x : COLUMNS) {
            auto& cap = frame.tiles(x, 32);
            cap = air;
            if (level > 0) {
                cap.liquidId = 1;
                cap.liquidLevel = level;
            }
        }
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, {}));
        select("interface");
        return pixels();
    };
    auto index = [&](int x, float depth) {
        auto p = Vec2U(camera.world_to_screen({x + 0.5f, 32 - depth}));
        return p.y() * WIDTH + p.x();
    };
    auto before = draw(0);
    for (int level : {1, 26, 64, 96, 128, 255}) {
        SCOPED_TRACE(level);
        auto during = draw(level);
        auto after = draw(0);
        EXPECT_EQ(after, before);
        for (int x : COLUMNS) {
            SCOPED_TRACE(x);
            for (float depth : {0.5f, 1.5f, 2.5f}) {
                SCOPED_TRACE(depth);
                auto i = index(x, depth);
                auto a = before[i][1], b = during[i][1];
                EXPECT_GT(a, 0);
                if (level == 1)
                    EXPECT_NEAR(a, b, 2);
                // The farthest mirror also fades at the capture boundary.
                if (level <= 96)
                    EXPECT_GT(b, depth < 2.0f ? a / 2 : 0);
                if (level == 255 && x != 60)
                    EXPECT_EQ(b, 0);
                if (depth == 1.5f)
                    RecordProperty(std::format("level{}_x{}", level, x),
                                   std::format("{}/{}/{}", a, b, after[i][1]));
            }
        }
    }

    // Without reflection, the upper film must not deepen the other liquid.
    checked(configuration->set("waterReflectionStrength", 0.0));
    auto dry = draw(0);
    auto wet = draw(96);
    for (int x : {64, 68}) {
        auto i = index(x, 1.5f);
        EXPECT_EQ(dry[i][1], 0);
        EXPECT_GT(dry[i][2], 0);
        EXPECT_EQ(dry[i], wet[i]);
    }

    // Droplets over a partially filled row don't touch the surface. A solid
    // ceiling over a film, on the other hand, must keep the pool sealed.
    checked(configuration->set("waterReflectionStrength", 1.0));
    for (int x : COLUMNS)
        frame.tiles(x, 31).liquidLevel = 192;
    auto gap = draw(0);
    auto suspended = draw(64);
    for (int x : COLUMNS) {
        auto i = index(x, 1.5f);
        EXPECT_GT(gap[i][1], 0);
        EXPECT_EQ(gap[i], suspended[i]);
        frame.tiles(x, 31).liquidLevel = 255;
        frame.tiles(x, 33).foreground = 1;
    }
    auto sealed = draw(64);
    for (int x : COLUMNS)
        EXPECT_EQ(sealed[index(x, 1.5f)][1], 0);
}

TEST_F(VulkanRendererRegression, WaterAbsorptionFollowsConnectedPoolUnderOverhangs) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_water_bridge_assets(logger, overlay);
    checked(File::write_file(String(R"({
      "liquidId":1, "name":"pool", "tickDelta":1, "texture":"/white.png",
      "color":[255,255,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0,
      "opticalProperties":{"absorption":[0.10,0.065,0.045],"reflectivity":0}
    })"),
                             File::relative_to(overlay, "pool.liquid")));
    checked(File::write_file(String(R"({
      "liquidId":2, "name":"clear", "tickDelta":1, "texture":"/white.png",
      "color":[255,255,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0,
      "opticalProperties":{"absorption":[0,0,0],"reflectivity":0}
    })"),
                             File::relative_to(overlay, "clear.liquid")));
    auto root = world_painter_test_root(directory, overlay);
    auto configuration = checked(root->configuration());
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("waterEffects", true));
    checked(configuration->set("waterShadowStrength", 0.0));
    checked(configuration->set("waterSpecularStrength", 0.0));
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    load_water_surface_config();
    load_water_surface_effects();
    checked(renderer->set_output_settings({RenderOutputMode::Sdr, 0.0f}));

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    frame.tileMinPosition = {0, 0};
    checked(frame.tiles.set_size({128, 96}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    auto fill = [&](int x, int top, bool capped, int id = 1) {
        for (int y = 1; y < top; ++y) {
            auto& tile = frame.tiles(x, y);
            tile.liquidId = id;
            tile.liquidLevel = 255;
        }
        if (capped)
            frame.tiles(x, top).foreground = 1;
    };
    auto& camera = painter->camera();
    camera.set_screen_size({WIDTH, HEIGHT});
    camera.set_pixel_ratio(0.25f);
    auto paint = [&](float centerY) {
        painter->set_camera_position(frame.geometry, {64, centerY});
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, {}));
        select("interface");
        return pixels();
    };
    auto sample = [&](auto const& image, float x, float y) {
        auto p = Vec2U(camera.world_to_screen({x, y}));
        return image[p.y() * WIDTH + p.x()];
    };
    auto expected = [](double depth) {
        return sdr_reference({std::exp(-0.10 * depth), std::exp(-0.065 * depth),
                              std::exp(-0.045 * depth)},
                             0.0);
    };

    // The first overhang touches the waterline. The second dips four tiles
    // into the pool. A separate capped pool lies beyond a different liquid.
    frame.tiles.fill(air);
    for (int x = 44; x < 84; ++x) {
        if (x < 67)
            fill(x, 44, false);
        else if (x < 70)
            fill(x, 44, true);
        else if (x < 76)
            fill(x, 40, true);
        else
            fill(x, 32, true, x == 76 ? 2 : 1);
    }
    auto image = paint(32);
    for (int y : {36, 28, 20}) {
        auto left = sample(image, 66.75f, y + 0.25f);
        auto right = sample(image, 67.25f, y + 0.25f);
        RecordProperty(std::format("boundary_y{}", y),
                       std::format("{},{},{}/{},{},{}", left[0], left[1], left[2], right[0],
                                   right[1], right[2]));
        EXPECT_EQ(left, right);
        EXPECT_EQ(left, sample(image, 75.75f, y + 0.25f));
        auto p = Vec2U(camera.world_to_screen({66.75f, y + 0.25f}));
        expect_pixel(image, WIDTH, p.x(), p.y(), expected(43.75 - y), 1);
    }
    auto pool = Vec2U(camera.world_to_screen({77.25f, 28.25f}));
    expect_pixel(image, WIDTH, pool.x(), pool.y(), expected(3.75), 1);
    auto clear = Vec2U(camera.world_to_screen({76.25f, 28.25f}));
    expect_pixel(image, WIDTH, clear.x(), clear.y(), expected(0.0), 1);

    // Follow the same pixel as the surface leaves the padded effect map.
    // Finally clip the snapshot exactly at the last known wet row.
    frame.tiles.fill(air);
    for (int x = 44; x < 84; ++x)
        fill(x, 70, x >= 67);
    auto upper = paint(48);
    auto deep = sample(upper, 66.75f, 40.25f);
    auto lower = paint(32);
    EXPECT_EQ(deep, sample(lower, 66.75f, 40.25f));
    EXPECT_EQ(deep, sample(lower, 67.25f, 40.25f));
    checked(frame.tiles.set_size({128, 70}));
    frame.tiles.fill(air);
    for (int x = 44; x < 84; ++x)
        fill(x, 70, false);
    auto clipped = paint(32);
    EXPECT_EQ(deep, sample(clipped, 67.25f, 40.25f));
}

TEST_F(VulkanRendererRegression, NarrowWorldOpticsFollowTerrainAcrossWetAndDryFrames) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_water_bridge_assets(logger, overlay);
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    writeAsset("pool.liquid", R"({
      "liquidId":1, "name":"pool", "tickDelta":1, "texture":"/white.png",
      "color":[0,0,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0,
      "opticalProperties":{"absorption":[0,0,0.7],"reflectivity":1}
    })");
    auto root = world_painter_test_root(directory, overlay);
    auto configuration = checked(root->configuration());
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("waterEffects", true));
    checked(configuration->set("waterShadowStrength", 0.0));
    checked(configuration->set("waterSpecularStrength", 0.0));
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    load_water_surface_config();
    load_water_surface_effects();

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(64, 128);
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    frame.tileMinPosition = {-9, 0};
    checked(frame.tiles.set_size({84, 66}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(air);
    RenderTile water = air;
    water.liquidId = 1;
    water.liquidLevel = 255;
    // The bridge crosses a chunk seam. Leave one air tile over the water
    // so that its open surface reflects the foreground in both chunks.
    // Visible x=55 aliases x=-9; its second snapshot copy stays air.
    constexpr std::array COLUMNS{-9, 28, 29, 30, 31, 32, 33, 34, 35};
    for (int x : COLUMNS)
        frame.tiles(x - frame.tileMinPosition.x(), 33).foreground = 1;
    auto fillPool = [&](RenderTile const& fill) {
        for (int x : COLUMNS)
            for (int y = 28; y < 32; ++y)
                frame.tiles(x - frame.tileMinPosition.x(), y) = fill;
    };

    auto& camera = painter->camera();
    camera.set_screen_size({WIDTH, HEIGHT});
    camera.set_pixel_ratio(0.25f);
    // Inspect the persistent captures independently of the final composite.
    solid("readReflection", R"({"blitFrameBuffer":"waterReflection"})");
    solid("readSurface", R"({"blitFrameBuffer":"waterSurface"})");
    auto paint = [&](float centerX, char const* output = "interface") {
        // 48 visible tiles plus the border put the map origin at -9, not
        // its nearest wrapped image at 55. Pan by half a tile (one pixel).
        painter->set_camera_position(frame.geometry, {centerX, 32});
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, {}));
        select(output);
        return pixels();
    };
    auto sample = [&](std::vector<Pixel> const& image, float x, float y) {
        auto pixel = Vec2U(camera.world_to_screen({x, y}));
        return image[pixel.y() * WIDTH + pixel.x()];
    };
    auto expectWet = [&](float centerX) {
        SCOPED_TRACE(centerX);
        auto image = paint(centerX);
        // Include the first and last pixel of the bridge after the pan.
        for (float x : {28.25f, 31.5f, 32.5f, 35.75f, 55.5f}) {
            SCOPED_TRACE(x);
            auto bridge = sample(image, x, 33.5f);
            EXPECT_GT(bridge[0], 0);
            EXPECT_LT(bridge[0], bridge[1]);  // Red absorbed by white terrain.
            auto deep = sample(image, x, 29.5f);
            EXPECT_GT(deep[2], 0);
            EXPECT_LT(deep[2], sample(image, x, 31.5f)[2]);  // Blue absorbed with depth.
        }
        for (float x : {31.5f, 32.5f}) {
            // Only the reflected bridge can contribute red and green here.
            auto reflected = sample(image, x, 30.5f);
            EXPECT_GT(reflected[0], 0);
            EXPECT_LT(reflected[0], reflected[1]);
        }
    };
    fillPool(water);
    expectWet(32.0f);

    // After a pan, the old bridge's right edge would be black in a fresh capture.
    checked(configuration->set("waterReflectionStrength", 0.0));
    auto unreflected = paint(34.0f);
    EXPECT_EQ(sample(unreflected, 31.5f, 30.5f)[1], 0);
    EXPECT_LT(sample(unreflected, 31.5f, 29.5f)[2], sample(unreflected, 31.5f, 31.5f)[2]);
    EXPECT_GT(sample(paint(34.0f, "readReflection"), 37.5f, 33.5f)[1], 0);

    checked(configuration->set("waterReflectionStrength", 1.0));
    for (int x : COLUMNS)
        frame.tiles(x - frame.tileMinPosition.x(), 32).foreground = 1;
    EXPECT_GT(sample(paint(34.0f, "readReflection"), 37.5f, 33.5f)[1], 0);
    for (int x : COLUMNS)
        frame.tiles(x - frame.tileMinPosition.x(), 32) = air;

    fillPool(air);
    // The only remaining liquid ends exactly at the bottom viewport edge.
    frame.tiles(31 - frame.tileMinPosition.x(), 15) = water;
    EXPECT_GT(sample(paint(34.0f, "readSurface"), 31.5f, 29.5f)[2], 0);
    frame.tiles(31 - frame.tileMinPosition.x(), 15) = air;
    auto dry = paint(32.0f);
    EXPECT_EQ(sample(dry, 31.5f, 30.5f), (Pixel{0, 0, 0, 255}));
    EXPECT_EQ(sample(dry, 55.5f, 29.5f), (Pixel{0, 0, 0, 255}));
    fillPool(water);
    expectWet(32.5f);

    // An override using the same config can read the reflection even with
    // strength zero and no visible water. Shift the new bridge down four tiles.
    fillPool(air);
    frame.tiles(31 - frame.tileMinPosition.x(), 15) = water;
    checked(configuration->set("waterReflectionStrength", 0.0));
    effect("water", bundled_effect_config("water"),
           "outColor = texelFetch(reflectionScene, min(ivec2(gl_FragCoord.xy) + ivec2(0, 8), "
           "ivec2(screenSize) - 1), 0);");
    painter->invalidate_lighting_texture();
    auto custom = paint(34.0f);
    EXPECT_GT(sample(custom, 28.5f, 29.5f)[1], 0);
    EXPECT_EQ(sample(custom, 37.5f, 29.5f)[1], 0);
}

TEST_F(VulkanRendererRegression, WorldWaterSurfacePreservesForegroundAndNonOptedLiquids) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_world_painter_assets(overlay);
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    writeAsset("water.liquid", R"({
      "liquidId":1, "name":"water", "tickDelta":1, "texture":"/water.png",
      "color":[24,72,220,200], "bottomLightMix":[20,80,200], "textureMovementFactor":0,
      "opticalProperties":{
        "absorption":[1.8,0.5,0.2], "reflectivity":0.8, "specularity":0.5,
        "refractionStrength":1.5, "roughness":0.15
      }
    })");
    writeAsset("legacy.liquid", R"({
      "liquidId":2, "name":"legacy", "tickDelta":1, "texture":"/legacy.png",
      "color":[190,60,20,210], "bottomLightMix":[180,90,40], "textureMovementFactor":0
    })");
    for (auto const& name : std::array<String, 2>{"water.png", "legacy.png"}) {
        Buffer png;
        checked(Image::filled({8, 8}, Vec4B::filled(255)).write_png(logger, png));
        checked(File::write_file(png.take_data(), File::relative_to(overlay, name)));
    }
    writeAsset("leaf.material", R"({
      "materialId":3, "materialName":"leaf", "category":"test", "collisionKind":"Platform",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/leaf.config", "renderParameters":{}
    })");
    writeAsset("leaf.config", R"({
      "texture":"/leaf.png", "representativePiece":"body", "rules":{},
      "pieces":{"body":{"textureSize":[8,8],"texturePosition":[0,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["body",[0,0]]]}]]]
    })");
    Buffer leafPng;
    checked(Image::filled({8, 8}, Vec4B(40, 200, 40, 255)).write_png(logger, leafPng));
    checked(File::write_file(leafPng.take_data(), File::relative_to(overlay, "leaf.png")));
    writeAsset("bank.material", R"({
      "materialId":4, "materialName":"bank", "category":"test", "collisionKind":"Block",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/leaf.config", "renderParameters":{}
    })");
    writeAsset("clearwater.liquid", R"({
      "liquidId":3, "name":"clearwater", "tickDelta":1, "texture":"/water.png",
      "color":[255,255,255,0], "bottomLightMix":[0,0,0], "textureMovementFactor":0,
      "opticalProperties":{"absorption":[0,0,0],"reflectivity":0,"refractionStrength":0}
    })");

    Root::Settings settings{};
    settings.assetSources = {overlay};
    settings.assetsSettings.assetTimeToLive = 600;
    settings.assetsSettings.allowRemoteAssets = false;
    settings.defaultConfiguration = json(R"({
      "enhancedLighting": false, "waterEffects": false,
      "waterReflectionStrength": 1, "waterRefractionStrength": 2,
      "waterShadowStrength": 1, "waterShadowDirection": [-0.6, 0.8]
    })");
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.logLevel = LogLevel::Error;
    auto casterImage = Image::filled({8, 8}, Vec4B(40, 200, 40, 255));
    checked(casterImage.fill_rect({2, 2}, {4, 4}, Vec4B(240, 30, 40, 0)));
    Buffer casterPng;
    checked(casterImage.write_png(logger, casterPng));
    checked(File::write_file(casterPng.take_data(), File::relative_to(overlay, "caster.png")));
    auto root = checked(Root::create(std::move(settings)));
    auto configuration = checked(root->configuration());
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.tileMinPosition = {0, 0};
    checked(frame.tiles.set_size({24, 16}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(air);
    auto tileAt = [&](Vec2I position) -> RenderTile& {
        return frame.tiles(position.x(), position.y());
    };
    for (int x = 6; x < 10; ++x)
        for (int y = 8; y < 11; ++y) {
            auto& tile = tileAt({x, y});
            tile = air;
            tile.liquidId = 1;
            tile.liquidLevel = 255;
        }
    for (int x = 11; x < 14; ++x)
        for (int y = 8; y < 11; ++y) {
            auto& tile = tileAt({x, y});
            tile = air;
            tile.liquidId = 2;
            tile.liquidLevel = 255;
        }
    // A partial opted-in tile over a partial non-opted tile keeps the legacy
    // centered-square shape; the same tile over a full non-opted tile is
    // bottom-anchored. Shape is explicit per tile, so neither depends on the
    // lower liquid's opt-in state.
    tileAt({11, 9}).liquidLevel = 128;
    for (auto position : {Vec2I{11, 10}, Vec2I{12, 10}}) {
        auto& tile = tileAt(position);
        tile = air;
        tile.liquidId = 1;
        tile.liquidLevel = 128;
    }
    // A non-empty, non-blocking foreground below still selects the bottom
    // anchored shape even though its liquid is partial and non-opted.
    tileAt({13, 9}).foreground = 3;
    tileAt({13, 9}).liquidLevel = 128;
    {
        auto& tile = tileAt({13, 10});
        tile = air;
        tile.liquidId = 1;
        tile.liquidLevel = 128;
    }
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    constexpr Vec2F CENTER{9, 9};
    constexpr Vec2F OVERLAY_POSITION{7.5f, 9.0f};
    frame.foregroundOverlays.push_back(
        Drawable::make_poly(PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f)), Color::rgb(255, 0, 255),
                            OVERLAY_POSITION));
    painter->camera().set_screen_size({WIDTH, HEIGHT});
    painter->camera().set_pixel_ratio(1.0f);
    painter->set_camera_position(frame.geometry, CENTER);

    auto paint = [&] {
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, [] { return std::expected<bool, StarException>(true); }));
        select("interface");
        auto size = painter->camera().screen_size();
        return pixels(size.x(), size.y());
    };
    auto sample = [&](std::vector<Pixel> const& image, Vec2F world, unsigned width = WIDTH) {
        auto pixel = painter->camera().world_to_screen(world);
        return image[static_cast<unsigned>(pixel.y()) * width + static_cast<unsigned>(pixel.x())];
    };
    constexpr Vec2F WATER_SAMPLE{6.5f, 9.0f};
    constexpr Vec2F LEGACY_SAMPLE{11.5f, 9.0f};
    constexpr Vec2F DRY_SAMPLE{4.5f, 6.5f};
    constexpr Vec2F CENTERED_INSIDE{11.5f, 10.26f};
    constexpr Vec2F CENTERED_OUTSIDE{11.1f, 10.9f};
    constexpr Vec2F BOTTOM_INSIDE{12.1f, 10.1f};
    constexpr Vec2F PLATFORM_INSIDE{13.1f, 10.1f};

    // A preference written after this frame chose its targets belongs to the next
    // frame. No water effects or auxiliary targets exist for this first draw.
    auto legacy = configuration->snapshot();
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"FromSetting"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));
    WorldFrames frames;
    auto frozen = checked(
        frames.publish({}, {painter->camera().render_transform(), PresentationContext(1.f, 0)},
                       [&](WorldRenderData& output) -> std::expected<void, StarException> {
                           output.geometry = frame.geometry;
                           output.isFullbright = frame.isFullbright;
                           output.skyRenderData = frame.skyRenderData;
                           output.tileMinPosition = frame.tileMinPosition;
                           output.tiles = frame.tiles;
                           output.foregroundOverlays = frame.foregroundOverlays;
                           return {};
                       }));
    checked(configuration->set("waterEffects", true));
    checked(renderer->start_frame());
    select("world");
    checked(painter->render(*frozen, legacy));
    select("interface");
    auto first = pixels();
    load_water_surface_config();
    load_water_surface_effects();

    auto overlayPixel = painter->camera().world_to_screen(OVERLAY_POSITION);
    auto enabled = paint();
    expect_pixel(enabled, WIDTH, overlayPixel.x(), overlayPixel.y(), {255, 0, 255, 255}, 0);
    checked(configuration->set("waterEffects", false));
    auto disabled = paint();
    EXPECT_EQ(first, disabled);
    expect_pixel(disabled, WIDTH, overlayPixel.x(), overlayPixel.y(), {255, 0, 255, 255}, 0);
    EXPECT_NE(sample(enabled, WATER_SAMPLE), sample(disabled, WATER_SAMPLE));
    EXPECT_EQ(sample(enabled, LEGACY_SAMPLE), sample(disabled, LEGACY_SAMPLE));
    EXPECT_EQ(sample(enabled, DRY_SAMPLE), sample(disabled, DRY_SAMPLE));
    EXPECT_NE(sample(enabled, CENTERED_INSIDE), sample(disabled, CENTERED_INSIDE));
    EXPECT_EQ(sample(enabled, CENTERED_OUTSIDE), sample(disabled, CENTERED_OUTSIDE));
    EXPECT_NE(sample(enabled, BOTTOM_INSIDE), sample(disabled, BOTTOM_INSIDE));
    EXPECT_NE(sample(enabled, PLATFORM_INSIDE), sample(disabled, PLATFORM_INSIDE));

    // Re-enabling and reloading retained effects must not keep a retired mask.
    checked(configuration->set("waterEffects", true));
    EXPECT_EQ(paint(), enabled);
    load_water_surface_effects();
    EXPECT_EQ(paint(), enabled);

    // World, reflection and water consume one publication, with independent uniforms.
    frame.isFullbright = false;
    frame.lightMap = Lightmap(4, 4);
    for (unsigned y = 0; y != 4; ++y)
        for (unsigned x = 0; x != 4; ++x)
            checked(frame.lightMap.set(x, y, Vec3F::filled(1.0f)));
    frame.lightMinPosition = {0, 0};
    frame.lightMapRevision = LightmapRevision{1, 1};
    auto& uploads = vk.lightMapUploads.emplace();
    auto litEnabled = paint();
    EXPECT_EQ(std::ranges::count_if(uploads,
                                    [](auto const& upload) {
                                        return upload.region.imageExtent.width == 4 &&
                                               upload.region.imageExtent.height == 4;
                                    }),
              1);
    vk.lightMapUploads.reset();
    expect_pixel(litEnabled, WIDTH, overlayPixel.x(), overlayPixel.y(), {255, 0, 255, 255}, 2);
    checked(configuration->set("waterEffects", false));
    auto litDisabled = paint();
    EXPECT_NE(sample(litEnabled, WATER_SAMPLE), sample(litDisabled, WATER_SAMPLE));
    EXPECT_EQ(sample(litEnabled, LEGACY_SAMPLE), sample(litDisabled, LEGACY_SAMPLE));
    EXPECT_EQ(sample(litEnabled, CENTERED_OUTSIDE), sample(litDisabled, CENTERED_OUTSIDE));
    EXPECT_NE(sample(litEnabled, BOTTOM_INSIDE), sample(litDisabled, BOTTOM_INSIDE));
    checked(configuration->set("waterEffects", true));
    frame.isFullbright = true;
    frame.lightMapRevision.reset();

    // Resizing allocates new surface targets; the opt-in liquid boundary and the
    // foreground overlay are re-evaluated against the new maps.
    constexpr Vec2U SMALLER{80, 48};
    resize(SMALLER);
    painter->camera().set_screen_size(SMALLER);
    painter->set_camera_position(frame.geometry, CENTER);
    auto resizedEnabled = paint();
    overlayPixel = painter->camera().world_to_screen(OVERLAY_POSITION);
    expect_pixel(resizedEnabled, SMALLER[0], overlayPixel.x(), overlayPixel.y(), {255, 0, 255, 255},
                 0);
    checked(configuration->set("waterEffects", false));
    auto resizedDisabled = paint();
    EXPECT_NE(sample(resizedEnabled, WATER_SAMPLE, SMALLER[0]),
              sample(resizedDisabled, WATER_SAMPLE, SMALLER[0]));
    EXPECT_EQ(sample(resizedEnabled, LEGACY_SAMPLE, SMALLER[0]),
              sample(resizedDisabled, LEGACY_SAMPLE, SMALLER[0]));
    EXPECT_EQ(sample(resizedEnabled, DRY_SAMPLE, SMALLER[0]),
              sample(resizedDisabled, DRY_SAMPLE, SMALLER[0]));
    EXPECT_NE(sample(resizedEnabled, CENTERED_INSIDE, SMALLER[0]),
              sample(resizedDisabled, CENTERED_INSIDE, SMALLER[0]));
    EXPECT_EQ(sample(resizedEnabled, CENTERED_OUTSIDE, SMALLER[0]),
              sample(resizedDisabled, CENTERED_OUTSIDE, SMALLER[0]));
    EXPECT_NE(sample(resizedEnabled, BOTTOM_INSIDE, SMALLER[0]),
              sample(resizedDisabled, BOTTOM_INSIDE, SMALLER[0]));
    EXPECT_NE(sample(resizedEnabled, PLATFORM_INSIDE, SMALLER[0]),
              sample(resizedDisabled, PLATFORM_INSIDE, SMALLER[0]));
    checked(configuration->set("waterEffects", true));
    effect("inspectSpriteMask", json(R"({
        "includeVBTextures": false,
        "frameBufferTextures": [{"framebuffer":"waterSpriteOcclusion", "texture":"maskMap"}],
        "effectTextures": {"maskMap":{"textureUniform":"maskMap", "textureAddressing":"clamp", "textureFiltering":"nearest"}}
    })"),
           "outColor = vec4(texture(maskMap, uv).r, 0, 0, 1);");
    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    constexpr Vec2F CASTER_POSITION{7, 11};
    constexpr Vec2F OVERLAY_SPRITE_POSITION{9, 11};
    constexpr Vec2F NON_CASTER_POSITION{11, 11};
    auto sprite = [&](Vec2F position) {
        return checked(Drawable::make_image(*metadata, AssetPath("/caster.png"), 1.f / TILE_PIXELS,
                                            false, position));
    };
    frame.entityDrawables.resize(2);
    auto& caster = frame.entityDrawables[0];
    caster.castsWaterSpriteShadow = true;

    // Neither a distant sprite nor one merely touching the right edge can cast
    // a shadow. Seed the target so consuming an empty mask pass darkens the water.
    caster.layers.append(RENDER_LAYER_PLAYER, sprite({40, 11}));
    caster.layers.append(RENDER_LAYER_PLAYER, sprite({14, 11}));
    solid("seedSpriteMask", R"({"frameBuffer":"waterSpriteOcclusion"})");
    checked(renderer->start_frame());
    select("seedSpriteMask");
    quad(SMALLER.x(), SMALLER.y());
    select("world");
    checked(painter->render(frame, {}));
    select("interface");
    EXPECT_EQ(pixels(SMALLER.x(), SMALLER.y()), resizedEnabled);

    caster.layers.append(RENDER_LAYER_PLAYER, sprite(CASTER_POSITION));
    caster.layers.append(RENDER_LAYER_OVERLAY, sprite(OVERLAY_SPRITE_POSITION));
    frame.entityDrawables[1].layers.append(RENDER_LAYER_PLAYER, sprite(NON_CASTER_POSITION));
    auto paintMask = [&] {
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, {}));
        select("inspectSpriteMask");
        quad(SMALLER[0], SMALLER[1]);
        return pixels(SMALLER[0], SMALLER[1]);
    };
    auto expectMask = [&](std::vector<Pixel> const& image, Vec2F origin, Vec2F offset,
                          Pixel value) {
        auto pixel = painter->camera().world_to_screen(origin) + offset;
        expect_pixel(image, SMALLER[0], pixel.x(), pixel.y(), value, 0);
    };
    constexpr Pixel BLOCKED{255, 0, 0, 255};
    constexpr Pixel OPEN{0, 0, 0, 255};
    auto covered = paintMask();
    expectMask(covered, CASTER_POSITION, {1, 1}, BLOCKED);
    expectMask(covered, CASTER_POSITION, {4, 4}, OPEN);
    expectMask(covered, OVERLAY_SPRITE_POSITION, {1, 1}, OPEN);
    expectMask(covered, NON_CASTER_POSITION, {1, 1}, OPEN);
    auto shadowOn = paint();
    load_water_effect();
    EXPECT_EQ(paint(), shadowOn);
    caster.castsWaterSpriteShadow = false;
    expectMask(paintMask(), CASTER_POSITION, {1, 1}, OPEN);
    auto shadowOff = paint();
    // The exact same sprites were painted into both world captures; only
    // participation in the occlusion pass changed.
    auto low = painter->camera().world_to_screen({7.0f, 9.0f});
    auto high = painter->camera().world_to_screen({9.0f, 11.0f});
    unsigned darkened = 0;
    for (int y = int(low.y()); y < int(high.y()); ++y)
        for (int x = int(low.x()); x < int(high.x()); ++x) {
            auto index = y * SMALLER.x() + x;
            darkened += shadowOn[index][2] < shadowOff[index][2];
        }
    EXPECT_GT(darkened, 0u);

    // The seed effect above is a second writer, so its mask cannot be
    // retained. Start a normal single-writer generation for the cache cases.
    EXPECT_FALSE(renderer->can_cache_terrain_pass(false));
    load_water_surface_config();
    load_water_surface_effects();

    // A lamp crossing one silhouette moves its shadow to the opposite side.
    // A transparent, optically neutral liquid lets us observe whether the back
    // wall accidentally receives the shadow a second time during composition.
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("waterReflectionStrength", 0.0));
    checked(configuration->set("waterRefractionStrength", 0.0));
    checked(configuration->set("waterSpecularStrength", 0.0));
    frame.isFullbright = false;
    frame.lightMapRevision = LightmapRevision{2, 1};
    sky.dayLevel = 0;
    frame.tiles.fill(air);
    frame.foregroundOverlays.clear();
    frame.entityDrawables.resize(1);
    auto placeActor = [&](float x) {
        caster.layers.prepare_frame();
        for (int row = 0; row < 2; ++row)
            caster.layers.append(RENDER_LAYER_PLAYER, sprite({x, 10.0f + row}));
    };
    placeActor(8.5f);
    for (int x = 0; x < 24; ++x)
        for (int y = 0; y < 16; ++y) {
            auto& t = tileAt({x, y});
            t.background = 4;
            if (x < 9 && y <= 9)
                t.foreground = 4;
            if (x >= 9 && y <= 9) {
                t.liquidId = 3;
                t.liquidLevel = 255;
            }
        }
    frame.surfaceLightEmitterCount = 1;
    auto& torch = frame.surfaceLightEmitters[0];
    torch.color = Vec3F::filled(1.0f);
    torch.range = 12.0f;
    torch.radius = 0.25f;
    auto casterDelta = [&](float lightX) {
        torch.position = {lightX, 13.0f};
        caster.castsWaterSpriteShadow = false;
        auto clear = paint();
        caster.castsWaterSpriteShadow = true;
        auto cast = paint();
        std::array<int, 2> delta{};
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 48; ++x) {
                auto index =
                    (int(painter->camera().world_to_screen({6, 9}).y()) + y) * SMALLER.x() +
                    int(painter->camera().world_to_screen({6, 9}).x()) + x;
                delta[x / 24] += int(clear[index][1]) - int(cast[index][1]);
            }
        return std::pair{delta, std::move(cast)};
    };
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    native.set_gpu_timing_enabled(true);
    auto [leftLamp, wetBacking] = casterDelta(7);
    EXPECT_GT(leftLamp[1], leftLamp[0]);
    auto [rightLamp, landAndWater] = casterDelta(11);
    EXPECT_GT(rightLamp[0], rightLamp[1]);
    // A stationary caster leaves all local light footprints, then re-enters.
    // Neither the old shadow nor the empty mask may survive that transition.
    torch.position = {52, 13};
    auto distant = paint();
    caster.castsWaterSpriteShadow = false;
    EXPECT_EQ(paint(), distant);
    caster.castsWaterSpriteShadow = true;
    torch.position = {11, 13};
    EXPECT_EQ(paint(), landAndWater);
    checked(configuration->set("waterEffects", false));
    auto [dryDelta, dryBacking] = casterDelta(7);
    EXPECT_GT(dryDelta[1], 0);
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_TRUE(std::isfinite(timing->total));
        EXPECT_GE(timing->total, 0.0);
        EXPECT_EQ(timing->water, 0.0);
        EXPECT_EQ(timing->worldReflection, 0.0);
        EXPECT_EQ(timing->postProcess, 0.0);
        EXPECT_NEAR(timing->total,
                    timing->terrainShadow + timing->terrainBounce + timing->waterSpriteMask +
                        timing->world + timing->postProcess + timing->other,
                    1.0e-5);
        RecordProperty("gpu_surface_ms",
                       std::format("bounce={} shadow={} mask={} total={}", timing->terrainBounce,
                                   timing->terrainShadow, timing->waterSpriteMask, timing->total));
    }
    ASSERT_TRUE(renderer->can_cache_terrain_pass(false));
    ASSERT_TRUE(renderer->can_cache_terrain_pass(true));
    // The mask clears every frame. Neither it nor the expensive terrain passes
    // should run for the same inputs, even after an identical light publication.
    frame.lightMapRevision = LightmapRevision{2, 2};
    EXPECT_EQ(paint(), dryBacking);
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_EQ(timing->terrainShadow, 0.0);
        EXPECT_EQ(timing->terrainBounce, 0.0);
        EXPECT_EQ(timing->waterSpriteMask, 0.0);
    }
    // Screen translation is independent of the tile-relative indirect atlas.
    // Compare both seams, a reversal, an unaligned step and a tile crossing.
    auto pan = [&](Vec2F offset) {
        painter->set_camera_position(frame.geometry, CENTER + offset);
        auto moved = paint();
        painter->invalidate_lighting_texture();
        auto fresh = paint();
        if (fresh != moved) {
            auto const mismatch = std::ranges::mismatch(fresh, moved);
            auto index = static_cast<unsigned>(mismatch.in1 - fresh.begin());
            auto size = painter->camera().screen_size();
            auto quality =
                checked(checked(configuration->get("terrainShadowQuality", 1)).as<std::int64_t>());
            ADD_FAILURE() << "pan " << offset.x() << "," << offset.y() << " at " << size.x() << "x"
                          << size.y() << ", divisor " << (4u >> quality) << ", first pixel "
                          << index % size.x() << "," << index / size.x();
        }
    };
    painter->set_camera_position(frame.geometry, CENTER + Vec2F(0.25f, 0.25f));
    auto diagonal = paint();
    EXPECT_NE(diagonal, dryBacking);
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_EQ(timing->terrainBounce, 0.0);
    }
    painter->invalidate_lighting_texture();
    EXPECT_EQ(paint(), diagonal);
    pan({0, 0});
    pan({0.125f, 0});
    pan({1, 0});
    checked(configuration->set("waterEffects", true));
    pan({0.75f, 0.5f});
    placeActor(8.75f);
    pan({0.5f, 0.25f});
    placeActor(8.5f);
    checked(configuration->set("waterEffects", false));
    pan({0, 0});
    EXPECT_EQ(paint(), dryBacking);

    // Replacing targets without changing the window size loses both cached images.
    load_water_surface_config();
    load_water_surface_effects();
    EXPECT_EQ(paint(), dryBacking);
    checked(configuration->set("terrainShadows", false));
    auto noShadow = casterDelta(7);
    EXPECT_EQ(noShadow.first[0], 0);
    EXPECT_EQ(noShadow.first[1], 0);
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_EQ(timing->terrainShadow, 0.0);
        EXPECT_EQ(timing->waterSpriteMask, 0.0);
    }
    checked(configuration->set("terrainBounce", false));
    checked(configuration->set("materialReflection", false));
    auto opticsDisabled = paint();
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_EQ(timing->terrainBounce, 0.0);
        EXPECT_EQ(timing->terrainShadow, 0.0);
    }
    checked(configuration->set("enhancedLighting", false));
    EXPECT_EQ(paint(), opticsDisabled);
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("terrainShadows", true));
    checked(configuration->set("terrainBounce", true));
    checked(configuration->set("materialReflection", true));
    native.set_gpu_timing_enabled(false);
    // Compare the submerged back wall to the same wall without a water pass,
    // away from the bank (including pixels underneath the actor's shadow).
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) {
            auto origin = painter->camera().world_to_screen({9.5f, 9.0f});
            auto index = (int(origin.y()) + y) * SMALLER.x() + int(origin.x()) + x;
            EXPECT_NEAR(wetBacking[index][1], dryBacking[index][1], 1);
        }
    checked(configuration->set("waterEffects", true));
    // Walk across the bank in quarter-tile increments. With the lamp directly
    // overhead the projection remains visible throughout and follows the actor.
    int firstLand = 0;
    for (int step = 0; step <= 8; ++step) {
        float x = 7.5f + step * 0.25f;
        placeActor(x);
        auto delta = casterDelta(x + 0.5f).first;
        EXPECT_GT(delta[0] + delta[1], 0) << x;
        if (step == 0)
            firstLand = delta[0] - delta[1];
        if (step == 8) {
            EXPECT_GT(firstLand, 0);
            EXPECT_GT(delta[1], delta[0]);
        }
    }

    checked(configuration->set("waterEffects", false));
    constexpr Vec2U ODD{95, 63};
    resize(ODD);
    painter->camera().set_screen_size(ODD);
    painter->set_camera_position(frame.geometry, CENTER);
    // Check both ends of each move against an uncached render, including
    // removal, light-map clamping, a second atlas patch and a terrain edit.
    auto compareFull = [&] {
        auto partial = paint();
        painter->invalidate_lighting_texture();
        EXPECT_EQ(paint(), partial);
        return partial;
    };
    for (int quality : {0, 2, 1}) {
        checked(configuration->set("terrainShadowQuality", quality));
        load_water_surface_config(4u >> quality);
        load_water_surface_effects();
        sky.dayLevel = 0.75f;
        frame.surfaceLightEmitterCount = 2;
        frame.surfaceLightEmitters[1] = torch;
        frame.surfaceLightEmitters[1].position = {12, 11};
        torch.position = {7, 13};
        placeActor(8.5f);
        auto before = paint();
        placeActor(9.5f);
        EXPECT_NE(compareFull(), before);
        // Disjoint silhouettes change together, then the second disappears.
        // Both old projections must be cleared, including across the lamp.
        caster.layers.append(RENDER_LAYER_PLAYER, sprite({5.5f, 11.0f}));
        auto separated = compareFull();
        placeActor(10.25f);
        caster.layers.append(RENDER_LAYER_PLAYER, sprite({6.25f, 11.0f}));
        EXPECT_NE(compareFull(), separated);
        // Removing an overlapping footprint must preserve the stationary
        // caster. Compare against its original image, not just the same grid.
        placeActor(9.5f);
        auto alone = compareFull();
        caster.layers.append(RENDER_LAYER_PLAYER, sprite({9.0f, 10.0f}));
        EXPECT_NE(compareFull(), alone);
        placeActor(9.5f);
        EXPECT_EQ(compareFull(), alone);
        caster.castsWaterSpriteShadow = false;
        compareFull();
        caster.castsWaterSpriteShadow = true;
        torch.position = {11, 12};
        compareFull();
        frame.surfaceLightEmitterCount = 1;
        compareFull();
        auto& wall = tileAt({10, 11});
        wall.foreground = 4;
        compareFull();
        wall.foreground = EMPTY_MATERIAL_ID;
        compareFull();
        checked(frame.lightMap.set(3, 3, Vec3F::filled(1.6f)));
        frame.lightMapRevision = LightmapRevision{3, 1};
        compareFull();
        checked(frame.lightMap.set(3, 3, Vec3F::filled(1.0f)));
        frame.lightMapRevision = LightmapRevision{3, 2};
        compareFull();
        pan({0.5f, 0.5f});
        pan({0, 0});
    }
    // A wide penumbra crossing a tile boundary must still see the transparent
    // cutout in the caster. Compare accelerated cells against the ordinary
    // material map and unrestricted alpha sampling, not just a cold cache.
    sky.dayLevel = 0;
    torch.radius = 2;
    torch.position = {5.75f, 12.5f};
    placeActor(7.875f);
    auto left = paint();
    placeActor(10.125f);
    auto right = paint();
    EXPECT_NE(left, right);
    solid("otherMaskWriter", R"({"frameBuffer":"waterSpriteOcclusion"})");
    EXPECT_FALSE(renderer->can_cache_terrain_pass(false));
    EXPECT_EQ(paint(), right);
    placeActor(7.875f);
    EXPECT_EQ(paint(), left);

    load_water_surface_config();
    load_water_surface_effects();
    effect("customShadowReader", json(R"({
        "includeVBTextures": false,
        "frameBufferTextures": [{"framebuffer":"terrainShadow", "texture":"rawMap"}],
        "effectTextures": {"rawMap":{"textureUniform":"rawMap"}}
    })"),
           "outColor = texture(rawMap, uv);");
    EXPECT_FALSE(renderer->can_cache_terrain_pass(false));
    load_water_surface_config();
    load_water_surface_effects();
    ASSERT_TRUE(renderer->can_cache_terrain_pass(false));
    effect("terrainShadow", bundled_effect_config("terrainShadow"), "outColor = vec4(1.0);");
    EXPECT_FALSE(renderer->can_cache_terrain_pass(false));
}

TEST_F(VulkanRendererRegression, ThreadedSurfaceHistoryWaitsOnlyForPossibleRebuilds) {
    load_water_surface_config();
    load_water_surface_effects();
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    effect(frontend, "probe", json("{}"), "outColor = color;");
    ASSERT_TRUE(frontend.can_cache_terrain_pass(false));
    auto present = [&] {
        checked(frontend.finish_frame());
        auto ticket = frontend.frame_ticket();
        checked(frontend.consume_frame(ticket));
        auto image = present_pixels();
        checked(frontend.retire(ticket));
        return image;
    };

    checked(frontend.start_frame());
    present();
    ASSERT_FALSE(native.surface_rebuild_pending());
    auto before = frontend.surface_effect_revision();
    checked(frontend.start_frame(!native.surface_rebuild_pending()));
    EXPECT_TRUE(checked(frontend.switch_effect_config("probe")));
    checked(frontend.set_scissor_rect(RectI(0, 0, WIDTH / 2, HEIGHT)));
    EXPECT_EQ(frontend.surface_effect_revision(), before);
    EXPECT_FALSE(native.scissor_rect());
    frontend.render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT), Vec4B(255, 0, 0, 255)));
    checked(frontend.set_scissor_rect({}));
    auto image = present();
    expect_pixel(image, WIDTH, 8, 10, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, WIDTH - 8, 10, {0, 0, 0, 255});

    // Returning to the old extent does not cancel an intervening resize.
    checked(frontend.set_screen_size({0, 0}));
    checked(frontend.set_screen_size({WIDTH, HEIGHT}));
    checked(frontend.start_frame(!native.surface_rebuild_pending()));
    EXPECT_NE(frontend.surface_effect_revision(), before);
    EXPECT_EQ(frontend.surface_effect_revision(), native.surface_effect_revision());
    present();

    before = frontend.surface_effect_revision();
    checked(native.set_v_sync_enabled(true));
    ASSERT_TRUE(native.surface_rebuild_pending());
    checked(frontend.start_frame(!native.surface_rebuild_pending()));
    EXPECT_NE(frontend.surface_effect_revision(), before);
    present();
}

TEST_F(VulkanRendererRegression, SkippedThreadedFrameInvalidatesSurfaceHistory) {
    load_water_surface_config();
    load_water_surface_effects();
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(renderer->set_screen_size({0, 0}));
    checked(frontend.start_frame());
    checked(frontend.set_main_hdr(true));
    auto before = frontend.surface_effect_revision();
    checked(frontend.finish_frame());
    auto ticket = frontend.frame_ticket();
    checked(frontend.consume_frame(ticket));
    ImDrawData empty;
    EXPECT_FALSE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(frontend.retire(ticket));
    EXPECT_NE(frontend.surface_effect_revision(), before);
}

}  // namespace
