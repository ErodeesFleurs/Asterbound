#include <vulkan/vulkan.h>
#include "gtest/gtest.h"

import std;
import star.asset_path;
import star.asset_texture_group;
import star.format;
import star.renderer;
import star.renderer_vulkan;
import star.json;
import star.string;
import star.image;
import star.vector;
import star.rect;
import star.cellular_lighting;
import star.content_runtime;
import star.drawable;
import star.drawable_painter;
import star.entity_rendering_types;
import star.game_types;
import star.ref_ptr;
import star.root;
import star.image_metadata_database;
import star.main_thread_dispatcher;
import star.threaded_renderer;
import star.test_vulkan;

using namespace Star;
using namespace vulkan_test;

namespace {
TEST_F(VulkanRendererRegression, ShadowUpsamplingRejectsSamplesAcrossSolidEdges) {
    // A half-size target at an odd resolution straddles this exact tile edge.
    constexpr Vec2U ODD{95, 63};
    resize(ODD);
    load_water_surface_config();
    load_water_surface_effects();
    effect("shadowStep", json(R"({"includeVBTextures":false,"frameBuffer":"terrainShadow"})"),
           "outColor = vec4(vec3(gl_FragCoord.x < 23.0 ? 0.0 : 1.0), 1.0);");
    constexpr Vec2U SIZE{12, 8};
    std::vector<RgbaF> geometry(SIZE.x() * SIZE.y(), RgbaF{0, 0, 0, -1});
    for (unsigned y = 0; y < SIZE.y(); ++y)
        for (unsigned x = 0; x < 6; ++x)
            geometry[y * SIZE.x() + x][3] = -2;
    auto map = float_image(SIZE, std::span<RgbaF const>(geometry));
    auto light = Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);
    checked(renderer->start_frame());
    select("shadowStep");
    quad(ODD.x() / 2, ODD.y() / 2);
    select("world");
    for (String const& name :
         std::array<String, 3>{"materialForeground", "materialBackground", "materialResponse"})
        checked(renderer->set_effect_texture(name, ImageView(map)));
    checked(renderer->set_effect_texture("lightMap", ImageView(light)));
    checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(8, 8)));
    checked(renderer->set_effect_parameter("surfaceMapOffset", Vec2F(-1, 0)));
    checked(renderer->set_effect_parameter("lightMapEnabled", true));
    checked(renderer->set_effect_parameter("terrainShadowEnabled", true));
    checked(renderer->set_effect_parameter("enhancedLightingEnabled", true));
    checked(renderer->set_effect_parameter("waterDaylight", 1.0f));
    checked(renderer->set_effect_parameter("materialLayer", 2));
    renderer->render(RenderQuad(RectF(0, 0, ODD.x(), ODD.y()), Vec4B::filled(255), 1.0f));
    select("interface");
    auto frame = pixels(ODD.x(), ODD.y());
    expect_pixel(frame, ODD.x(), 46, 20, {0, 0, 0, 255}, 0);
    expect_pixel(frame, ODD.x(), 47, 20, {255, 255, 255, 255}, 0);
    expect_pixel(frame, ODD.x(), 94, 62, {255, 255, 255, 255}, 0);
}

TEST_F(VulkanRendererRegression, SunShadowSkipsContinuousSoilButNotAnOverhang) {
    load_water_surface_config(1);
    bundled_effect("terrainShadow", bundled_effect_config("terrainShadow"));
    effect("inspectShadow", json(R"({
        "includeVBTextures": false,
        "frameBufferTextures": [{"framebuffer":"terrainShadow", "texture":"rawMap"}],
        "effectTextures": {"rawMap":{"textureUniform":"rawMap"}}
    })"),
           "outColor = texelFetch(rawMap, ivec2(gl_FragCoord.xy), 0);");
    constexpr Vec2U SIZE{12, 8};
    std::vector<RgbaF> geometry(SIZE.x() * SIZE.y(), RgbaF{0, 0, 0, -1});
    for (unsigned y = 0; y < SIZE.y(); ++y)
        for (unsigned x = 0; x < SIZE.x(); ++x)
            if (y < 4 || (y == 5 && x >= 6))
                geometry[y * SIZE.x() + x][3] = -2;
    auto map = float_image(SIZE, std::span<RgbaF const>(geometry));
    checked(renderer->start_frame());
    select("terrainShadow");
    checked(renderer->set_effect_texture("materialForeground", ImageView(map)));
    checked(renderer->set_effect_parameter("surfaceScreenSize", Vec2F(WIDTH, HEIGHT)));
    checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(8, 8)));
    checked(renderer->set_effect_parameter("waterDaylight", 1.0f));
    checked(renderer->set_effect_parameter("waterShadowDirection", Vec2F(0, 1)));
    checked(renderer->set_effect_parameter("waterShadowStrength", 1.0f));
    quad(WIDTH, HEIGHT);
    select("inspectShadow");
    quad(WIDTH, HEIGHT);
    auto frame = pixels();

    // Crossing the first buried tile must not add a stripe to the light map.
    for (unsigned y = 16; y < 32; ++y)
        expect_pixel(frame, WIDTH, 20, y, {255, 255, 255, 255}, 0);
    // A separate roof shadows both depths without removing diffuse skylight.
    for (unsigned y : {20u, 28u}) {
        auto shade = frame[y * WIDTH + 76][0];
        EXPECT_GT(shade, 0);
        EXPECT_LT(shade, 255);
    }
}

TEST_F(VulkanRendererRegression, SparseBounceDispatchMatchesRasterAndPreservesCleanPatches) {
    load_water_surface_config();
    auto config = bundled_effect_config("terrainBounce");
    auto fragment = checked(bundled_shader("vulkan/terrainBounce.frag")
                                .replace("#include \"surface_receiver.glsl\"",
                                         bundled_shader("vulkan/surface_receiver.glsl")));
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "inspectBounce", json(R"({
      "includeVBTextures":false,
      "frameBufferTextures":[{"framebuffer":"terrainBounce","texture":"atlas"}],
      "effectTextures":{"atlas":{"textureUniform":"atlas"}},
      "effectParameters":{"row":{"type":"int","uniform":"row","default":0}}
    })"),
           "outColor = vec4(4.0 * texelFetch(atlas, ivec2(gl_FragCoord.xy) + ivec2(0,row), 0).rgb, "
           "1);");
    constexpr Vec2U SIZE{32, 32};
    std::vector<RgbaF> geometry(32 * 32, {0, 0, 0, -1});
    for (unsigned y = 0; y < 32; ++y)
        for (unsigned x = 0; x < 32; ++x) {
            if ((x + 2) % 7 == 0 || (y == 14 && x % 3))
                geometry[y * 32 + x] = {0, 0, 0, -2};
            if (x == 11)
                geometry[y * 32 + x] = {0.25f, 0.1f, 0.05f, 2.25f};
            if (y == 22)
                geometry[y * 32 + x] = {0, 0, 0, -3};
        }
    auto cells = float_image(SIZE, std::span<RgbaF const>(geometry));
    std::ranges::fill(geometry, RgbaF{0, 0.9f, 0, 0});
    auto response = float_image(SIZE, std::span<RgbaF const>(geometry));
    std::array<RgbaF, 12> lights{{{0.5f, 12.25f, 12, 1},
                                  {1, 0, 0, 0},
                                  {0, 0, 1, 0},
                                  {7.5f, 15.75f, 9, 1},
                                  {0, 1, 0, 1},
                                  {-1, 0, 0.5f, 0},
                                  {16.25f, 18.5f, 8, 1},
                                  {0, 0, 1, 0},
                                  {0, 0, 1, 0},
                                  {31.5f, 10.5f, 11, 1},
                                  {1, 1, 1, 0},
                                  {0, 0, 1, 0}}};
    auto emitters = float_image({3, 4}, std::span<RgbaF const>(lights));
    for (unsigned i = 0; i < 4; ++i)
        lights[3 * i + 1] = {0, 0, 0, 0};
    auto dark = float_image({3, 4}, std::span<RgbaF const>(lights));
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    auto capture = [&](unsigned mask, Image const& sources, bool measure = false) {
        std::vector<Pixel> atlas;
        for (unsigned row = 0; row < 384; row += HEIGHT) {
            checked(threaded.start_frame());
            if (!row) {
                EXPECT_TRUE(checked(threaded.switch_effect_config("terrainBounce")));
                checked(threaded.set_effect_texture("materialForeground", ImageView(cells)));
                checked(threaded.set_effect_texture("materialResponse", ImageView(response)));
                checked(threaded.set_effect_texture("waterEmitters", ImageView(sources)));
                checked(threaded.set_effect_parameter("waterEmitterCount", 4));
                checked(threaded.set_effect_parameter("surfaceWorldWidth", 32.f));
                checked(threaded.render_terrain_bounce(mask));
            }
            EXPECT_TRUE(checked(threaded.switch_effect_config("inspectBounce")));
            checked(threaded.set_effect_parameter("row", int(row)));
            threaded.render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT)));
            checked(threaded.finish_frame());
            auto ticket = threaded.frame_ticket();
            checked(threaded.consume_frame(ticket));
            auto slice = present_pixels();
            checked(threaded.retire(ticket));
            if (measure) {
                if (auto timing = native.gpu_timings())
                    std::fprintf(stderr, "bounce_dispatches=%u bounce_ms=%.6f\n", vk.dispatches,
                                 timing->terrainBounce);
                return slice;
            }
            atlas.insert(atlas.end(), slice.begin(), slice.end());
        }
        return atlas;
    };

    // A replacement vertex must stay on the original authored draw path.
    checked(threaded.load_effect_config("terrainBounce", config,
                                        {{"vertex", String(std::string_view(gVkVertex))},
                                         {"fragment", fragment}}));
    auto reference = capture(15, emitters);
    auto measure = [&] {
        if (std::getenv("ASTERBOUND_VK_STATS") && native.gpu_timing_supported()) {
            native.set_gpu_timing_enabled(true);
            for (unsigned i = 0; i < 12; ++i)
                EXPECT_TRUE(std::ranges::equal(capture(15, emitters, true),
                                               std::span(reference).first(WIDTH * HEIGHT)));
            native.set_gpu_timing_enabled(false);
        }
    };
    measure();
    EXPECT_EQ(vk.dispatches, 0u);
    auto empty = capture(15, dark);
    checked(threaded.load_effect_config("terrainBounce", config,
                                        {{"vertex", bundled_shader("vulkan/water.vert")},
                                         {"fragment", fragment}}));
    auto full = capture(15, emitters);
    EXPECT_EQ(full, reference);
    VkImageFormatProperties properties{};
    bool available =
        vk.computeQueue &&
        vkGetPhysicalDeviceImageFormatProperties(vk.physical, VK_FORMAT_R16G16B16A16_SFLOAT,
                                                 VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                                     VK_IMAGE_USAGE_SAMPLED_BIT |
                                                     VK_IMAGE_USAGE_STORAGE_BIT |
                                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                                 0, &properties) == VK_SUCCESS;
    if (available) {
        EXPECT_EQ(vk.dispatches, 1u);
        EXPECT_EQ(vk.dispatchDepth, 4u);
    }
    measure();
    auto sparse = capture(0b1010, dark);
    if (available)
        EXPECT_EQ(vk.dispatchDepth, 2u);
    for (unsigned i = 0; i < 4; ++i) {
        auto patch = [i](auto const& atlas) {
            return std::span(atlas).subspan(i * 96 * WIDTH, 96 * WIDTH);
        };
        EXPECT_FALSE(std::ranges::equal(patch(reference), patch(empty)));
        EXPECT_TRUE(std::ranges::equal(patch(sparse), patch(i % 2 ? empty : reference)));
    }
    auto submitted = vk.dispatches;
    EXPECT_EQ(capture(0, emitters), sparse);
    EXPECT_EQ(vk.dispatches, submitted);
    EXPECT_EQ(capture(0b1010, emitters), reference);
}

TEST_F(VulkanRendererRegression, TerrainBounceUsesDirectEmittersAndRespectsCaveWalls) {
    load_water_surface_config();
    load_water_surface_effects();

    constexpr Vec2U MAP_SIZE{12, 8};
    constexpr RgbaF AIR{0.0f, 0.0f, 0.0f, -1.0f};
    constexpr RgbaF SOLID{0.0f, 0.0f, 0.0f, -2.0f};
    constexpr RgbaF UNKNOWN{0.0f, 0.0f, 0.0f, -3.0f};
    constexpr Pixel AMBIENT{24, 24, 24, 255};
    constexpr Vec2F SCALE{8.0f, 8.0f};
    std::vector<RgbaF> background(MAP_SIZE[0] * MAP_SIZE[1], AIR);
    std::vector<RgbaF> response(MAP_SIZE[0] * MAP_SIZE[1]);
    auto backImage = float_image(MAP_SIZE, std::span<RgbaF const>(background));
    auto responseImage = float_image(MAP_SIZE, std::span<RgbaF const>(response));
    Image light = Image::filled({1, 1}, Vec4B(24, 24, 24, 255), PixelFormat::RGB24);
    std::array<RgbaF, 3> emitter{{{2.8f, 3.5f, 8.0f, 0.25f}, {1, 0, 0, 0}, {0, 0, 1, 0}}};
    auto emitterImage = float_image({3, 1}, std::span<RgbaF const>(emitter));
    auto draw = [&](bool enhanced, int emitterCount, int materialLayer, RgbaF partition,
                    Vec2F const& offset = Vec2F{}) {
        auto foreground = background;
        for (unsigned y = 0; y < MAP_SIZE[1]; ++y) {
            foreground[y * MAP_SIZE[0] + 1] = SOLID;  // Lit donor facing the left chamber.
            foreground[y * MAP_SIZE[0] + 4] = partition;
            foreground[y * MAP_SIZE[0] + 7] = SOLID;  // Faces the lamp across the partition.
        }
        auto foregroundImage = float_image(MAP_SIZE, std::span<RgbaF const>(foreground));
        checked(renderer->start_frame());
        if (enhanced && emitterCount) {
            select("terrainBounce");
            checked(renderer->set_effect_texture("materialForeground", ImageView(foregroundImage)));
            checked(renderer->set_effect_texture("materialResponse", ImageView(responseImage)));
            checked(renderer->set_effect_texture("waterEmitters", ImageView(emitterImage)));
            checked(renderer->set_effect_parameter("waterEmitterCount", emitterCount));
            quad(96, 96);
        }
        select("world");
        checked(renderer->set_effect_parameter("terrainBounceEnabled", true));
        checked(renderer->set_effect_texture("materialBackground", ImageView(backImage)));
        checked(renderer->set_effect_texture("materialForeground", ImageView(foregroundImage)));
        checked(renderer->set_effect_texture("materialResponse", ImageView(responseImage)));
        checked(renderer->set_effect_texture("waterEmitters", ImageView(emitterImage)));
        checked(renderer->set_effect_texture("lightMap", ImageView(light)));
        checked(renderer->set_effect_parameter("surfaceMapScale", SCALE));
        checked(renderer->set_effect_parameter("surfaceMapOffset", offset));
        checked(renderer->set_effect_parameter("lightMapScale", SCALE));
        checked(renderer->set_effect_parameter("lightMapEnabled", true));
        checked(renderer->set_effect_parameter("lightMapMultiplier", 1.0f));
        checked(renderer->set_effect_parameter("enhancedLightingEnabled", enhanced));
        checked(renderer->set_effect_parameter("materialLayer", materialLayer));
        checked(renderer->set_effect_parameter("waterEmitterCount", emitterCount));
        renderer->render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT), Vec4B::filled(255), 1.0f));
        select("interface");
        return pixels();
    };
    auto pixel = [](std::vector<Pixel> const& frame, unsigned x, unsigned y) {
        return frame[y * WIDTH + x];
    };

    expect_pixel(draw(false, 1, 1, SOLID), WIDTH, 20, 28, AMBIENT);
    expect_pixel(draw(true, 0, 1, SOLID), WIDTH, 20, 28, AMBIENT);
    expect_pixel(draw(true, 1, 0, SOLID), WIDTH, 20, 28, AMBIENT);
    auto closed = draw(true, 1, 1, SOLID);
    auto lit = pixel(closed, 20, 28);
    EXPECT_GT(lit[0], AMBIENT[0] + 14);
    EXPECT_EQ(lit[1], AMBIENT[1]);
    EXPECT_EQ(lit[2], AMBIENT[2]);
    expect_pixel(closed, WIDTH, 44, 28, AMBIENT);
    expect_pixel(draw(true, 1, 1, UNKNOWN), WIDTH, 44, 28, AMBIENT);
    EXPECT_GT(pixel(draw(true, 1, 1, AIR), 44, 28)[0], AMBIENT[0] + 3);

    // Light the exposed face of a foreground tile without lighting its back.
    auto foreground = draw(true, 1, 2, SOLID);
    EXPECT_GT(pixel(foreground, 32, 28)[0], AMBIENT[0] + 8);
    expect_pixel(foreground, WIDTH, 39, 28, AMBIENT);

    // Different donor rows have different irradiance; the tent must suppress a
    // tile boundary step without flattening that gradient or swimming on pan.
    auto red = [&](unsigned y) { return int(pixel(closed, 20, y)[0]); };
    EXPECT_GT(red(28) - red(20), 8);
    EXPECT_LE(std::abs(red(24) - red(23)), 3);
    auto panned = draw(true, 1, 1, SOLID, {3.0f, -2.0f});
    for (unsigned y : {20u, 23u, 24u, 28u})
        expect_pixel(panned, WIDTH, 23, y - 2, pixel(closed, 20, y), 0);
}

TEST_F(VulkanRendererRegression, WorldEmissionCanChangeBetweenBatchesOnTheSameTarget) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    solid("display", R"({"blitFrameBuffer":"main"})");
    checked(renderer->start_frame());
    select("world");
    checked(renderer->set_effect_parameter("lightMapEnabled", false));
    checked(renderer->set_effect_parameter("worldEmissionEnabled", true));
    quad(WIDTH, HEIGHT, {255, 0, 0, 255});
    checked(renderer->set_effect_parameter("worldEmissionEnabled", false));
    quad(WIDTH / 2, HEIGHT, {0, 255, 0, 255});
    checked(renderer->set_scissor_rect(RectI(0, 0, WIDTH, HEIGHT / 2)));
    quad(WIDTH, HEIGHT, {0, 0, 255, 255});
    checked(renderer->set_scissor_rect({}));
    select("display");
    auto image = pixels();
    expect_pixel(image, WIDTH, 10, 10, {0, 0, 255, 255});
    expect_pixel(image, WIDTH, 10, 50, {0, 255, 0, 255});
    expect_pixel(image, WIDTH, 70, 50, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, WorldParticleEmissionMatchesExpandedQuads) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    effect("particleEmission", json(R"({
        "includeVBTextures": false,
        "worldEmissionTexture": "emission"
    })"),
           R"(
        outColor = vec4(texelFetch(emission, ivec2(gl_FragCoord.xy), 0).rgb, 1.0);
    )");
    auto green = checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(0, 255, 0, 255))));
    auto blue = checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(0, 0, 255, 254))));
    renderer->set_multi_texturing_enabled(true);
    auto paint = [&](bool expanded) {
        checked(renderer->start_frame());
        select("world");
        checked(renderer->set_effect_parameter("worldEmissionEnabled", true));
        checked(renderer->set_effect_parameter("lightMapEnabled", false));
        renderer->render(RenderQuad(RectF(4, 8, 28, 24), Vec4B(255, 0, 0, 255),
                                    -RenderVertex::EMISSIVE_MAGNITUDE));
        renderer->render(RenderQuad(green, RectF(16, 8, 40, 24), Vec4B(255, 255, 255, 128),
                                    RenderVertex::EMISSIVE_MAGNITUDE));
        renderer->render(RenderQuad(blue, RectF(40, 8, 52, 24)));
        renderer->render(RenderQuad(green, RectF(48, 8, 60, 24)));
        if (expanded) {
            // A nonuniform quad forces the entire pending batch down the vertex path.
            RenderQuad gradient(RectF(-8, -8, -4, -4));
            gradient.a.color = Vec4B(0, 0, 0, 255);
            renderer->render(std::move(gradient));
        }
        select("particleEmission");
        quad(WIDTH, HEIGHT);
        return pixels();
    };
    auto sprites = paint(false);
    EXPECT_EQ(sprites, paint(true));
    expect_pixel(sprites, WIDTH, 8, 16, {255, 0, 0, 255}, 0);
    expect_pixel(sprites, WIDTH, 44, 16, {0, 0, 255, 255}, 0);
    expect_pixel(sprites, WIDTH, 50, 16, {0, 0, 0, 255}, 0);
    auto overlap = sprites[16 * WIDTH + 20];
    EXPECT_GT(overlap[0], 0u);
    EXPECT_GT(overlap[1], 0u);
}

TEST_F(VulkanRendererRegression, SourceAwareBloomSeparatesEquallyBrightWorldPixels) {
    checked(renderer->load_config(json(R"({
        "frameBuffers": {"main": {"hdr": "Disabled"}, "waterReflection": {}}
    })")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect_as("worldReflection", "world", "waterReflection");
    bundled_effect("interface", bundled_effect_config("interface"));
    effect("bloomProbe", json(R"({
        "includeVBTextures": false,
        "worldEmissionTexture": "emission",
        "frameBufferTextures": [{"framebuffer": "main", "texture": "scene"}],
        "effectTextures": {"scene": {"textureUniform": "scene"}}
    })"),
           R"(
        ivec2 pixel = ivec2(gl_FragCoord.xy);
        vec3 glow = vec3(0.0);
        for (int i = -2; i <= 2; ++i) {
            ivec2 p = clamp(pixel + ivec2(i, 0), ivec2(0), ivec2(screenSize) - ivec2(1));
            vec3 sampleColor = starColorState.y != 0.0 ? texelFetch(emission, p, 0).rgb
                                                        : texelFetch(scene, p, 0).rgb;
            glow += max(sampleColor - 0.5, 0.0);
        }
        outColor = vec4(texelFetch(scene, pixel, 0).rgb + glow * 0.2, 1.0);
    )");
    auto lamp = checked(renderer->create_texture(
        Image::filled({1, 1}, Vec4B(255, 255, 255, 254), PixelFormat::RGBA32)));
    auto white = checked(
        renderer->create_texture(Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGBA32)));
    constexpr RectF LAMP_RECT(24, 20, 32, 28);
    constexpr RectF COVERED_RECT(48, 20, 56, 28);
    constexpr RectF WALL_RECT(68, 20, 76, 28);
    constexpr RectF REFLECTION_RECT(36, 20, 44, 28);

    TileTestAssets assets;
    assets.write_png(logger, "white.png", Image::filled({1, 1}, Vec4B::filled(255)));
    auto root = assets.open_root();
    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    DrawablePainter
        painter(renderer,
                std::make_shared<AssetTextureGroup>(*root,
                                                    checked(renderer->create_texture_group())));
    auto fullbright =
        checked(Drawable::make_image(*metadata, AssetPath("/white.png"), 8.0f, false, {8, 20}));
    auto legacyLight =
        checked(Drawable::make_image(*metadata, AssetPath("/white.png"), 6.0f, false, {58, 20}));

    auto paint = [&](Vec2U size, bool sourceAware, bool bloom, bool authoredLamp = true) {
        checked(renderer->start_frame());
        select("world");
        checked(renderer->set_effect_parameter("worldEmissionEnabled", sourceAware));
        checked(renderer->set_effect_parameter("lightMapEnabled", false));
        renderer->render(RenderQuad(authoredLamp ? lamp : white, LAMP_RECT, Vec4B::filled(255), 1));
        renderer->render(RenderQuad(lamp, COVERED_RECT, Vec4B::filled(255), 1));
        renderer->render(RenderQuad(white, COVERED_RECT, Vec4B::filled(255), 1));
        renderer->render(RenderQuad(white, WALL_RECT, Vec4B::filled(255), 1));
        fullbright.fullbright = authoredLamp;
        legacyLight.spriteEmission = authoredLamp ? Drawable::SpriteEmission::LightSource
                                                  : Drawable::SpriteEmission::FromFullbright;
        checked(painter.draw_drawable(fullbright));
        checked(painter.draw_drawable(legacyLight));

        // This effect shares the world shader but draws only into a helper buffer.
        select("worldReflection");
        renderer->render(RenderQuad(lamp, REFLECTION_RECT, Vec4B::filled(255), 1));
        if (bloom) {
            select("bloomProbe");
            quad(size.x(), size.y());
        } else {
            select("interface");
        }
        return pixels(size.x(), size.y());
    };

    constexpr Vec2U SIZE{WIDTH, HEIGHT};
    constexpr Pixel WHITE{255, 255, 255, 255};
    constexpr Pixel BLACK{0, 0, 0, 255};
    auto scene = paint(SIZE, false, false);
    expect_pixel(scene, WIDTH, 26, 24, WHITE, 0);
    expect_pixel(scene, WIDTH, 10, 24, WHITE, 0);
    expect_pixel(scene, WIDTH, 60, 24, WHITE, 0);
    expect_pixel(scene, WIDTH, 70, 24, WHITE, 0);
    auto fallback = paint(SIZE, false, true);
    EXPECT_GT(fallback[24 * WIDTH + 23][0], 10u);
    EXPECT_EQ(fallback[24 * WIDTH + 23], fallback[24 * WIDTH + 67]);

    auto sourceAware = paint(SIZE, true, true);
    EXPECT_GT(sourceAware[24 * WIDTH + 23][0], 10u);
    EXPECT_GT(sourceAware[24 * WIDTH + 7][0], 10u);
    EXPECT_GT(sourceAware[24 * WIDTH + 57][0], 10u);
    expect_pixel(sourceAware, WIDTH, 67, 24, BLACK, 0);
    expect_pixel(sourceAware, WIDTH, 47, 24, BLACK, 0);
    expect_pixel(sourceAware, WIDTH, 35, 24, BLACK, 0);
    // Emission from the last frame must not survive on unmarked geometry.
    auto unmarked = paint(SIZE, true, true, false);
    for (unsigned x : {7u, 23u, 57u})
        expect_pixel(unmarked, WIDTH, x, 24, BLACK, 0);
    EXPECT_EQ(paint(SIZE, false, true), fallback);

    constexpr Vec2U SMALLER{80, 48};
    resize(SMALLER);
    auto resized = paint(SMALLER, true, true);
    EXPECT_GT(resized[24 * SMALLER.x() + 23][0], 10u);
    expect_pixel(resized, SMALLER.x(), 67, 24, BLACK, 0);
}

}  // namespace
