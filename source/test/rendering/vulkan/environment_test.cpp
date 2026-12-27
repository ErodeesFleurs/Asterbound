#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.asset_path;
import star.buffer;
import star.byte_array;
import star.directives;
import star.file;
import star.font;
import star.font_texture_group;
import star.text_painter;
import star.format;
import star.renderer;
import star.resource_budget;
import star.logging;
import star.json;
import star.string;
import star.image;
import star.vector;
import star.rect;
import star.matrix3;
import star.color;
import star.content_runtime;
import star.environment_painter;
import star.game_types;
import star.material_types;
import star.parallax;
import star.random;
import star.ref_ptr;
import star.root;
import star.sky_render_data;
import star.sky_types;
import star.tile_painter;
import star.world_camera;
import star.world_geometry;
import star.world_render_data;
import star.world_tiles;
import star.main_thread_dispatcher;
import star.threaded_renderer;
import star.test_vulkan;

using namespace Star;
using namespace vulkan_test;

namespace {
class TileDirectiveRegression : public VulkanRendererRegression {
    void TestBody() override {
        TileTestAssets assets;
        assets.write_asset("directive.material", R"({
      "materialId":1, "materialName":"directive", "category":"test",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/directive.config",
      "renderParameters":{"colorDirectives":["?setcolor=ff0000","?setcolor=00ff00"]}
    })");
        assets.write_asset("directive.matmod", R"({
      "modId":1, "modName":"directive",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/directive.config",
      "renderParameters":{"colorDirectives":["?setcolor=0000ff","?setcolor=ffff00"],
                          "matches":[["main",[{"matchAllPoints":[],"pieces":[["half",[4,0]]]}]]]}
    })");
        // Both slots sample exactly the same atlas rectangle. The material and
        // mod occupy opposite halves so that neither can hide the other's pixels.
        assets.write_asset("directive.config", R"({
      "texture":"/directive.png", "multiColored":true, "colorVariants":2,
      "representativePiece":"half", "rules":{},
      "pieces":{"half":{"textureSize":[4,8],"texturePosition":[0,0],"colorStride":[0,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["half",[0,0]]]}]]]
    })");
        assets.write_png(logger, "directive.png", Image::filled({4, 8}, {255, 255, 255, 255}));
        auto root = assets.open_root();

        WorldRenderData data;
        data.geometry = WorldGeometry(128, 128);
        data.tileMinPosition = {0, 0};
        checked(data.tiles.set_size({48, 48}));
        RenderTile emptyTile{};
        emptyTile.foreground = emptyTile.background = EMPTY_MATERIAL_ID;
        emptyTile.foregroundMod = emptyTile.backgroundMod = NO_MOD_ID;
        for (unsigned x = 0; x != 48; ++x)
            for (unsigned y = 0; y != 48; ++y)
                data.tiles(x, y) = emptyTile;
        auto& tile = data.tiles(24, 24);
        tile.foreground = 1;
        tile.foregroundMod = 1;

        WorldCamera camera;
        camera.set_world_geometry(data.geometry);
        camera.set_screen_size({WIDTH, HEIGHT});
        camera.set_center_world_position({24, 24}, true);
        auto materialPixel = camera.world_to_screen({24.25f, 24.5f});
        auto modPixel = camera.world_to_screen({24.75f, 24.5f});
        std::array const expectedMaterial{Pixel{255, 0, 0, 255}, Pixel{0, 255, 0, 255}};
        std::array const expectedMod{Pixel{0, 0, 255, 255}, Pixel{255, 255, 0, 255}};
        auto draw = [&](TilePainter& painter, unsigned slot, std::string const& phase) {
            auto location = std::source_location::current();
            testing::ScopedTrace trace(location.file_name(), location.line(), phase);
            tile.foregroundColorVariant = static_cast<MaterialColorVariant>(slot);
            checked(renderer->start_frame());
            select("internal");
            checked(painter.setup(camera, data));
            checked(painter.render_foreground(TilePainter::tile_transformation(camera)));
            auto frame = pixels();
            auto materialX = static_cast<unsigned>(materialPixel.x());
            auto modX = static_cast<unsigned>(modPixel.x());
            auto y = static_cast<unsigned>(materialPixel.y());
            auto const& material = frame[y * WIDTH + materialX];
            auto const& mod = frame[y * WIDTH + modX];
            RecordProperty(phase, std::format("{:02x}{:02x}{:02x}/{:02x}{:02x}{:02x}", material[0],
                                              material[1], material[2], mod[0], mod[1], mod[2]));
            expect_pixel(frame, WIDTH, materialX, y, expectedMaterial[slot], 0);
            expect_pixel(frame, WIDTH, modX, y, expectedMod[slot], 0);
            painter.cleanup();
        };

        for (unsigned first : {0u, 1u}) {
            auto order = first == 0 ? std::string("ab_") : std::string("ba_");
            auto second = 1 - first;
            auto painter = checked(TilePainter::create(*root, renderer));
            draw(*painter, first, order + "cold");
            draw(*painter, second, order + "switched");
            draw(*painter, second, order + "warm");
            draw(*painter, first, order + "returned");
            auto fresh = checked(TilePainter::create(*root, renderer));
            draw(*fresh, second, order + "fresh");
        }
    }
};

auto const TILE_DIRECTIVE_REGISTRATION = [] {
    auto location = std::source_location::current();
    return testing::RegisterTest("TileDirectiveRegression", "TileDirectiveSlotsAreIndependent",
                                 nullptr, nullptr, location.file_name(),
                                 static_cast<int>(location.line()), [] {
                                     return std::make_unique<TileDirectiveRegression>().release();
                                 });
}();

TEST_F(VulkanRendererRegression, TerrainChunkSeamPreservesTranslucentSubmissionOrder) {
    TileTestAssets assets;
    assets.write_asset("fringe.material", R"({
      "materialId":1, "materialName":"fringe", "category":"test",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/fringe.config", "renderParameters":{}
    })");
    assets.write_asset("fringe.config", R"({
      "texture":"/fringe.png", "representativePiece":"body", "rules":{},
      "pieces":{"body":{"textureSize":[8,8],"texturePosition":[0,0]},
                "edge":{"textureSize":[8,8],"texturePosition":[8,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["body",[0,0]],["edge",[8,0]]]}]]]
    })");
    auto atlas = Image::filled({16, 8}, {0, 255, 0, 128});
    checked(atlas.fill_rect({8, 0}, {8, 8}, Vec4B(255, 0, 0, 128)));
    assets.write_png(logger, "fringe.png", atlas);
    auto root = assets.open_root();

    WorldRenderData data;
    data.geometry = WorldGeometry(128, 128);
    data.tileMinPosition = {0, 0};
    checked(data.tiles.set_size({48, 48}));
    RenderTile empty{};
    empty.foreground = empty.background = EMPTY_MATERIAL_ID;
    empty.foregroundMod = empty.backgroundMod = NO_MOD_ID;
    data.tiles.fill(empty);
    // 13 -> 14 overlaps within one chunk; 15 -> 16 spans two chunks with equal z.
    for (auto x : {13, 14, 16})
        data.tiles(x, 8).foreground = 1;
    WorldCamera camera;
    camera.set_world_geometry(data.geometry);
    camera.set_screen_size({WIDTH, HEIGHT});
    camera.set_pixel_ratio(1.0f);
    camera.set_center_world_position({16, 8}, true);
    auto draw = [&](TilePainter& painter, Mat3F const& transformation) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter.setup(camera, data));
        checked(painter.render_foreground(transformation));
        auto frame = pixels();
        painter.cleanup();
        return frame;
    };
    auto sample = [&](auto const& frame, float x) {
        auto p = camera.world_to_screen({x, 8.5f});
        return frame[static_cast<unsigned>(p.y()) * WIDTH + static_cast<unsigned>(p.x())];
    };
    auto painter = checked(TilePainter::create(*root, renderer));
    auto const transformation = TilePainter::tile_transformation(camera);
    auto before = draw(*painter, transformation);
    auto overlap = sample(before, 14.5f);
    ASSERT_GT(overlap[0], 0);
    ASSERT_GT(overlap[1], overlap[0]);  // Green body is drawn over the preceding red edge.
    ASSERT_NE(sample(before, 16.5f), overlap);

    data.tiles(15, 8).foreground = 1;  // Chunk zero's hash range starts at world x = -2.
    auto after = draw(*painter, transformation);
    EXPECT_EQ(sample(after, 16.5f), overlap);
    auto fresh = checked(TilePainter::create(*root, renderer));
    EXPECT_EQ(after, draw(*fresh, transformation));

    // Widen only the preparation range. A changed seam in the middle of a
    // multi-batch snapshot must invalidate the same chunks as a narrow frame.
    camera.set_screen_size({1024, 768});
    camera.set_center_world_position({16, 8}, true);
    data.tiles(15, 8).foreground = EMPTY_MATERIAL_ID;
    EXPECT_EQ(before, draw(*painter, transformation));
    data.tiles(15, 8).foreground = 1;
    EXPECT_EQ(after, draw(*painter, transformation));
    camera.set_screen_size({WIDTH, HEIGHT});

    // Across the world seam at fractional zoom, compare the actual drawn pixels
    // against the old translate/scale/translate sequence and require a visible tile.
    data.tileMinPosition = {-16, 0};
    data.tiles.fill(empty);
    data.tiles(15, 8).foreground = 1;  // Wrapped world tile -1.
    camera.set_pixel_ratio(1.3f);
    camera.set_center_world_position({0.25f, 8}, true);
    auto const tileMin = Vec2F(camera.world_tile_rect().min());
    auto const screenMin = camera.world_screen_rect().min();
    float const scale = TILE_PIXELS * camera.pixel_ratio();
    auto previous = Mat3F::identity();
    previous.translate(-tileMin);
    previous.scale(scale);
    previous.translate((tileMin - screenMin) * scale);
    auto panned = draw(*painter, TilePainter::tile_transformation(camera));
    EXPECT_GT(sample(panned, -0.5f)[1], 0);
    EXPECT_EQ(panned, draw(*painter, previous));

    // Both pieces use the same image. A zero retention budget must still
    // allow the draw and release both the cached upload and its chunk pins.
    fresh.reset();
    painter.reset();
    root.reset();
    ResourceBudget budget;
    budget.textureBytes = 0;
    auto uncachedRoot = assets.open_root(budget);
    auto uncached = checked(TilePainter::create(*uncachedRoot, renderer));
    auto ledger = uncachedRoot->resource_ledger();
    for (unsigned i = 0; i < 2; ++i) {
        checked(renderer->start_frame());
        select("internal");
        checked(uncached->setup(camera, data));
        EXPECT_EQ(ledger->usage().textureBytes, atlas.size_bytes());
        checked(uncached->render_foreground(previous));
        uncached->cleanup();
        EXPECT_EQ(ledger->usage().textureBytes, 0u);
        EXPECT_EQ(panned, pixels());
    }
}

TEST_F(VulkanRendererRegression, TerrainChunkVariantsFollowWorldWidthAcrossSeam) {
    TileTestAssets assets;
    assets.write_asset("variants.material", R"({
      "materialId":1, "materialName":"variants", "category":"test",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/variants.config", "renderParameters":{}
    })");
    assets.write_asset("variants.matmod", R"({
      "modId":1, "modName":"variants",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/variants.config",
      "renderParameters":{"matches":[["main",[{"matchAllPoints":[],"pieces":[["half",[4,0]]]}]]]}
    })");
    assets.write_asset("variants.config", R"({
      "texture":"/variants.png", "representativePiece":"half", "rules":{},
      "pieces":{"half":{"textureSize":[4,8],"texturePosition":[0,0],
                        "variants":2,"variantStride":[4,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["half",[0,0]]]}]]]
    })");
    auto atlas = Image::filled({8, 8}, {255, 0, 0, 255});
    checked(atlas.fill_rect({4, 0}, {4, 8}, Vec4B(0, 255, 0, 255)));
    assets.write_png(logger, "variants.png", atlas);
    assets.write_asset("seam.liquid", R"({
      "liquidId":1, "name":"seam", "tickDelta":1, "texture":"/seam.png",
      "color":[0,0,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0
    })");
    assets.write_png(logger, "seam.png", Image::filled({8, 8}, {255, 255, 255, 255}));
    auto root = assets.open_root();

    WorldRenderData data;
    data.tileMinPosition = {-24, 0};
    checked(data.tiles.set_size({48, 24}));
    RenderTile empty{};
    empty.foreground = empty.background = EMPTY_MATERIAL_ID;
    empty.foregroundMod = empty.backgroundMod = NO_MOD_ID;
    data.tiles.fill(empty);
    auto tile = [&](int x, int y) -> RenderTile& {
        return data.tiles(static_cast<unsigned>(x - data.tileMinPosition.x()),
                          static_cast<unsigned>(y - data.tileMinPosition.y()));
    };
    for (int x = -5; x < 0; ++x) {
        for (int y = 6; y < 10; ++y) {
            tile(x, y).foreground = 1;
            tile(x, y).foregroundMod = 1;
        }
    }
    tile(3, 8).liquidId = 1;
    tile(3, 8).liquidLevel = 255;

    WorldCamera camera;
    camera.set_screen_size({WIDTH, HEIGHT});
    auto setWidth = [&](unsigned width) {
        data.geometry = WorldGeometry(width, 128);
        camera.set_world_geometry(data.geometry);
        camera.set_center_world_position({0, 8}, true);
    };
    auto draw = [&](TilePainter& painter, bool prepare = true) {
        checked(renderer->start_frame());
        select("internal");
        if (prepare)
            checked(painter.setup(camera, data));
        auto const transform = TilePainter::tile_transformation(camera);
        checked(painter.render_liquid(transform));
        checked(painter.render_foreground(transform));
        return pixels();
    };
    auto sample = [&](std::vector<Pixel> const& frame, Vec2F position) {
        auto p = camera.world_to_screen(position);
        return frame[static_cast<unsigned>(p.y()) * WIDTH + static_cast<unsigned>(p.x())];
    };

    auto reused = checked(TilePainter::create(*root, renderer));
    setWidth(128);
    auto narrow = draw(*reused);
    setWidth(160);
    tile(1, 8).foreground = 2;  // No such material in the fixture.
    EXPECT_FALSE(reused->setup(camera, data));
    EXPECT_EQ(narrow, draw(*reused, false));
    tile(1, 8).foreground = EMPTY_MATERIAL_ID;
    reused->cleanup();

    // The chunk indices and sampled tile bytes are unchanged. Only wrapping the
    // negative tile X for the random variant gives a different input.
    auto fresh = checked(TilePainter::create(*root, renderer));
    auto wide = draw(*fresh);
    for (float offset : {0.25f, 0.75f}) {  // Independent material and mod halves.
        SCOPED_TRACE(offset);
        bool changed = false;
        for (int x = -5; x < 0; ++x) {
            for (int y = 6; y < 10; ++y) {
                Vec2F position{x + offset, y + 0.5f};
                auto before = sample(narrow, position);
                auto after = sample(wide, position);
                EXPECT_TRUE((before[0] == 255 && before[1] == 0) ||
                            (before[0] == 0 && before[1] == 255));
                EXPECT_TRUE((after[0] == 255 && after[1] == 0) ||
                            (after[0] == 0 && after[1] == 255));
                changed |= before != after;
            }
        }
        ASSERT_TRUE(changed);
    }
    EXPECT_EQ(sample(narrow, {3.5f, 8.5f}), (Pixel{0, 0, 255, 255}));
    EXPECT_EQ(sample(wide, {3.5f, 8.5f}), sample(narrow, {3.5f, 8.5f}));
    EXPECT_EQ(wide, draw(*reused));
    reused->cleanup();
    EXPECT_EQ(wide, draw(*reused));
    reused->cleanup();
    setWidth(128);
    EXPECT_EQ(narrow, draw(*reused));

    // Keep every tile byte and chunk index unchanged. Replace the atlas and
    // liquid definition, including the opt-in used by a later surface pass.
    auto old = root->content().capture();
    assets.write_png(logger, "variants.png", Image::filled({8, 8}, {255, 255, 255, 255}));
    assets.write_asset("seam.liquid", R"({
      "liquidId":1, "name":"seam", "tickDelta":1, "texture":"/seam.png",
      "color":[255,0,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0,
      "opticalProperties":{"reflectivity":1}
    })");
    assets.write_asset("rendering.config", R"({
      "backgroundLayerColor":[255,255,255,255], "foregroundLayerColor":[0,255,255,255],
      "liquidDrawLevels":[0,1], "chunkCacheTimeout":600000, "textureTimeout":600000
    })");
    checked(root->hot_reload());
    auto surface = [&] {
        checked(reused->prepare_surface_maps(camera, data, true, true));
        return reused->has_surface_water();
    };
    EXPECT_FALSE(surface());
    tile(1, 8).foreground = 2;
    EXPECT_FALSE(reused->setup(camera, data));
    tile(1, 8).foreground = EMPTY_MATERIAL_ID;
    EXPECT_FALSE(surface());
    EXPECT_EQ(draw(*reused, false), narrow);
    auto replaced = draw(*reused);
    EXPECT_EQ(sample(replaced, {-1.75f, 8.5f}), (Pixel{0, 255, 255, 255}));
    EXPECT_EQ(sample(replaced, {-1.25f, 8.5f}), (Pixel{0, 255, 255, 255}));
    EXPECT_EQ(sample(replaced, {3.5f, 8.5f}), (Pixel{255, 0, 255, 255}));
    EXPECT_TRUE(surface());
    {
        auto binding = old.bind();
        EXPECT_EQ(draw(*reused), narrow);
        EXPECT_FALSE(surface());
    }
    EXPECT_EQ(draw(*reused), replaced);
    EXPECT_TRUE(surface());
}

TEST_F(VulkanRendererRegression, ParallaxTilesPreserveFrameZeroGeometryAndRetryTextures) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    auto writePng = [&](String const& name, Image const& image) {
        Buffer buffer;
        checked(image.write_png(logger, buffer));
        checked(File::write_file(buffer.take_data(), File::relative_to(overlay, name)));
    };
    writeAsset("preload.config", "[]");
    writeAsset("parallax_base.frames",
               R"({"frameList":{"0":[0,4,16,20],"2":[16,0,40,20]},"aliases":{"1":"0"}})");
    writeAsset("parallax_overlay.frames",
               R"({"frameList":{"2":[0,0,16,16]},"aliases":{"0":"2","1":"2"}})");
    auto base = Image::filled({40, 20}, {0, 255, 255, 255});
    checked(base.fill_rect({16, 0}, {8, 8}, Vec4B(255, 0, 0, 255)));
    checked(base.fill_rect({24, 0}, {16, 8}, Vec4B(0, 255, 0, 255)));
    checked(base.fill_rect({16, 8}, {8, 12}, Vec4B(255, 255, 0, 255)));
    checked(base.fill_rect({24, 8}, {16, 12}, Vec4B(255, 0, 255, 255)));
    writePng("parallax_base.png", base);
    writePng("parallax_overlay.png", Image::filled({16, 16}, {0, 0, 255, 128}));

    Root::Settings settings{};
    settings.assetSources = {overlay};
    settings.assetsSettings.workerPoolSize = 0;  // Keep first presentation cold deterministically.
    settings.assetsSettings.assetTimeToLive = 600;
    settings.assetsSettings.allowRemoteAssets = false;
    settings.defaultConfiguration = JsonObject{};
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.logLevel = LogLevel::Error;
    auto root = checked(Root::create(std::move(settings)));
    auto assets = checked(root->assets());
    auto painter = checked(EnvironmentPainter::create(*root, renderer));

    WorldCamera camera;
    camera.set_screen_size({WIDTH, HEIGHT});
    SkyRenderData sky{};
    sky.dayLength = 120;
    ParallaxLayer layer;
    layer.textures = {"/parallax_base.png", "/parallax_overlay.png"};
    layer.frameNumber = 3;
    layer.frameOffset = -1;  // Epoch zero selects frame two, not frame zero.
    layer.animationCycle = 3;
    layer.parallaxValue = {1, 1};
    layer.repeat = {false, false};
    layer.unlit = true;
    std::array samples{ParallaxLayerSample{.layer = std::cref(layer),
                                           .alpha = 0.5f,
                                           .parallaxOffset = {},
                                           .speed = {},
                                           .sourceIndex = 0,
                                           .submissionOrder = 0}};
    auto draw = [&](Vec2F worldPosition = {}) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render_parallax_layers(worldPosition, camera, samples, sky));
        return pixels();
    };
    Pixel const black{0, 0, 0, 255};
    expect_pixel(draw(), WIDTH, 50, 34, black);
    checked(assets->image(AssetPath("/parallax_base.png:2")));
    expect_pixel(draw(), WIDTH, 50, 34, {127, 0, 0, 255});
    checked(assets->image(AssetPath("/parallax_overlay.png:2")));
    auto stacked = draw();
    expect_pixel(stacked, WIDTH, 50, 34, {95, 0, 64, 255});
    expect_pixel(stacked, WIDTH, 58, 34, {0, 95, 64, 255});
    expect_pixel(stacked, WIDTH, 50, 43, {95, 95, 64, 255});
    expect_pixel(stacked, WIDTH, 64, 34, black);  // Frame two is wider than frame zero.
    expect_pixel(draw({100, 0}), WIDTH, 50, 34, black);
    expect_pixel(draw({0x1p32f, 0}), WIDTH, 50, 34,
                 black);  // Avoid an out-of-range tile index conversion.

    layer.repeat[0] = true;
    auto beforeSeam = draw({-0.25f, 0});
    auto afterSeam = draw({1.75f, 0});
    EXPECT_EQ(beforeSeam, afterSeam);  // One image period across the camera seam.
    expect_pixel(beforeSeam, WIDTH, 51, 34, {95, 0, 64, 255});

    layer.repeat = {false, true};
    layer.tileLimitTop = -8;
    auto fractionalTop = draw();
    expect_pixel(fractionalTop, WIDTH, 50, 33,
                 {95, 95, 64, 255});  // Clipped UV starts in the upper half.
    expect_pixel(fractionalTop, WIDTH, 50, 40, black);
    layer.tileLimitTop = -16;
    auto integerTop = draw();
    expect_pixel(integerTop, WIDTH, 50, 33, {95, 0, 64, 255});
    expect_pixel(integerTop, WIDTH, 50, 48, black);
    layer.tileLimitTop.reset();
    layer.tileLimitBottom = 8;
    auto fractionalBottom = draw();
    expect_pixel(fractionalBottom, WIDTH, 50, 23, black);
    expect_pixel(fractionalBottom, WIDTH, 50, 25, {95, 0, 64, 255});
    expect_pixel(fractionalBottom, WIDTH, 50, 31, {95, 0, 64, 255});
    expect_pixel(fractionalBottom, WIDTH, 50, 32, {95, 0, 64, 255});  // No double blending.
    expect_pixel(fractionalBottom, WIDTH, 50, 39, {95, 0, 64, 255});
    layer.tileLimitBottom = 0;  // Keep the complete row with y + 1 equal to the cutoff.
    auto integerBottom = draw();
    expect_pixel(integerBottom, WIDTH, 50, 14, black);
    expect_pixel(integerBottom, WIDTH, 50, 17, {95, 0, 64, 255});

    // Both limits cut the same negative-index row, leaving its middle four texels.
    samples.front().parallaxOffset[1] = -2;
    layer.tileLimitBottom = 8;
    layer.tileLimitTop = 4;
    auto strip = draw();
    expect_pixel(strip, WIDTH, 50, 23, black);
    expect_pixel(strip, WIDTH, 50, 24, {95, 0, 64, 255});
    expect_pixel(strip, WIDTH, 50, 27, {95, 95, 64, 255});
    expect_pixel(strip, WIDTH, 50, 28, black);
    layer.tileLimitTop = 12;
    EXPECT_EQ(draw(), std::vector<Pixel>(WIDTH * HEIGHT, black));

    layer.tileLimitBottom.reset();
    layer.tileLimitTop.reset();
    layer.repeat = {true, true};
    samples.front().parallaxOffset = {-2.25f, -3.75f};
    samples.front().speed = {-4, 2};
    sky.epochTime = 120;
    for (float zoom : {1.27f, 1.28f, 1.29f, 1.30f}) {
        SCOPED_TRACE(zoom);
        camera.set_pixel_ratio(zoom);
        auto nearby = draw();
        // The same fractional tile phase, many complete image periods away.
        EXPECT_EQ(draw({0x1p25f, -0x1p25f}), nearby);
        EXPECT_TRUE(std::ranges::all_of(nearby, [](Pixel const& p) {
            // One translucent overlay, including over the magenta quadrant.
            return (p[2] >= 63 && p[2] <= 65) || (p[2] >= 158 && p[2] <= 160);
        }));
    }

    camera.set_pixel_ratio(1);
    samples.front().parallaxOffset = {};
    samples.front().speed = {};
    sky.epochTime = 0;
    layer.repeat = {false, false};
    layer.textures = {"/parallax_base.png:2"};
    layer.frameOffset = 0;
    expect_pixel(draw(), WIDTH, 50, 34, {0, 127, 127, 255});
    layer.frameOffset = -1;
    expect_pixel(draw(), WIDTH, 50, 34, {127, 0, 0, 255});
    layer.frameOffset = 0;
    expect_pixel(draw(), WIDTH, 50, 34, {0, 127, 127, 255});
    layer.frameNumber = 1;  // Static paths retain the source's explicit subpath.
    expect_pixel(draw(), WIDTH, 50, 34, {127, 0, 0, 255});
    layer.directives = "?flipx";
    expect_pixel(draw(), WIDTH, 50, 34, {0, 127, 0, 255});
    layer.textures.front() = "/parallax_overlay.png";
    expect_pixel(draw(), WIDTH, 50, 34, {0, 0, 64, 255});
    expect_pixel(draw(), WIDTH, 66, 34, black);
    writePng("parallax_overlay.png", Image::filled({24, 16}, {255, 255, 0, 255}));
    checked(root->hot_reload());
    expect_pixel(draw(), WIDTH, 66, 34, {127, 127, 0, 255});
}

TEST_F(VulkanRendererRegression, SunRaysFollowDefinitionAndAnimateWithoutChangingPattern) {
    TileTestAssets fixture;
    fixture.write_png(logger, "sun.png", Image::filled({8, 8}, {0, 0, 0, 0}));
    auto root = fixture.open_root();
    root->presentation_random().seed(73);
    auto painter = checked(EnvironmentPainter::create(*root, renderer));
    auto blue = std::make_shared<SkyRenderDefinition>();
    blue->parameters.sunType = "cold";
    blue->settings = json(R"({"sun":{
        "image":"/sun.png","radius":0,"scale":0.25,"rayColor":[255,0,0],
        "dynamicImage":{"enabled":true,"rayColors":{"cold":[0,0,255]}}
    }})");
    SkyRenderData sky{};
    sky.type = SkyType::Atmospheric;
    sky.definition = blue;
    sky.topRectColor = Color::rgb(255, 255, 255);
    sky.mainSkyColor = Color::rgb(0, 0, 0);
    sky.dayLength = 1;
    sky.timeOfDay = 0.25f;
    sky.skyAlpha = 1;
    sky.dayLevel = 1;
    auto draw = [&](float pixelRatio = 1.0f) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render_front_orbiters(pixelRatio, {WIDTH, HEIGHT}, sky));
        return pixels();
    };
    auto bright = draw();
    ASSERT_TRUE(std::ranges::any_of(bright, [](Pixel p) { return p[2] != 0; }));
    EXPECT_TRUE(std::ranges::all_of(bright, [](Pixel p) { return p[0] == 0 && p[1] == 0; }));

    sky.timeOfDay = 0.072f;
    auto dawn = draw();
    EXPECT_NE(dawn, bright);
    EXPECT_TRUE(std::ranges::equal(dawn, bright, [](Pixel a, Pixel b) { return a[2] <= b[2]; }));
    sky.timeOfDay = 0.25f;
    sky.skyAlpha = 0;
    std::vector<Pixel> const black(WIDTH * HEIGHT, Pixel{0, 0, 0, 255});
    EXPECT_EQ(draw(), black);
    sky.skyAlpha = 1;

    // An invalid replacement must not inherit the prior color or submit a partial ray.
    auto broken = std::make_shared<SkyRenderDefinition>();
    broken->settings = json(R"({"sun":{"image":"/sun.png","radius":0,"rayColor":[1,2]}})");
    sky.definition = broken;
    checked(renderer->start_frame());
    select("internal");
    EXPECT_FALSE(painter->render_front_orbiters(1.0f, {WIDTH, HEIGHT}, sky));
    EXPECT_EQ(pixels(), black);

    // A missing dynamic color falls back to red. Halving the scale and doubling the zoom
    // must reproduce the original pattern in the new channel.
    auto red = std::make_shared<SkyRenderDefinition>();
    red->parameters.sunType = "warm";
    red->settings = json(R"({"sun":{
        "image":"/sun.png","radius":0,"scale":0.125,"rayColor":[255,0,0],
        "dynamicImage":{"enabled":true,"rayColors":{"cold":[0,0,255]}}
    }})");
    sky.definition = red;
    auto fallback = draw(2.0f);
    EXPECT_TRUE(std::ranges::equal(fallback, bright, [](Pixel a, Pixel b) {
        return a[0] == b[2] && a[1] == 0 && a[2] == 0;
    }));
    sky.definition = blue;
    EXPECT_EQ(draw(), bright);
    painter->update(2.0f);
    EXPECT_NE(draw(), bright);
}

TEST_F(VulkanRendererRegression, PlanetHorizonWaitsForEveryHalfAndPreservesLayerOrder) {
    TileTestAssets fixture;
    fixture.write_png(logger, "west.png", Image::filled({16, 12}, {255, 0, 0, 255}));
    fixture.write_png(logger, "east.png", Image::filled({12, 12}, {0, 255, 0, 255}));
    fixture.write_png(logger, "westLight.png", Image::filled({8, 8}, {0, 0, 255, 128}));
    fixture.write_png(logger, "eastLight.png", Image::filled({6, 8}, {255, 0, 0, 128}));
    auto root = fixture.open_root();
    auto assets = checked(root->assets());
    auto painter = checked(EnvironmentPainter::create(*root, renderer));
    auto definition = std::make_shared<SkyRenderDefinition>();
    definition->settings = json(R"({"planetHorizon":{"scale":1}})");
    definition->parameters.horizonImages = {{"/west.png", "/east.png"},
                                            {"/westLight.png", "/eastLight.png"}};
    SkyRenderData sky{};
    sky.type = SkyType::Orbital;
    sky.definition = definition;
    sky.worldOffset = {4, -8};
    auto draw = [&] {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render_planet_horizon(1.0f, {WIDTH, HEIGHT}, sky));
        return pixels();
    };

    // With zero asset workers, only explicitly resolved halves become available.
    checked(assets->image(AssetPath("/west.png")));
    checked(assets->image(AssetPath("/east.png")));
    checked(assets->image(AssetPath("/westLight.png")));
    Pixel const black{0, 0, 0, 255};
    EXPECT_EQ(draw(), std::vector<Pixel>(WIDTH * HEIGHT, black));
    checked(assets->image(AssetPath("/eastLight.png")));
    auto ready = draw();
    expect_pixel(ready, WIDTH, 27, 10, black);
    expect_pixel(ready, WIDTH, 28, 10, {255, 0, 0, 255});
    expect_pixel(ready, WIDTH, 43, 10, {127, 0, 128, 255});
    expect_pixel(ready, WIDTH, 44, 10, {128, 127, 0, 255});
    expect_pixel(ready, WIDTH, 55, 10, {0, 255, 0, 255});
    expect_pixel(ready, WIDTH, 56, 10, black);
    sky.worldRotation = std::numbers::pi_v<float> / 2;
    auto rotated = draw();
    expect_pixel(rotated, WIDTH, 41, 18, {0, 255, 0, 255});
    expect_pixel(rotated, WIDTH, 41, 10, {128, 127, 0, 255});
    expect_pixel(rotated, WIDTH, 46, 10, black);
    sky.worldRotation = 0;

    // A pending first half must not hide a later load error or submit any partial layer.
    auto broken = std::make_shared<SkyRenderDefinition>();
    broken->settings = definition->settings;
    broken->parameters.horizonImages = {{"/pending.png", "/east.png"},
                                        {"/westLight.png", "/broken.png"}};
    sky.definition = std::move(broken);
    ASSERT_FALSE(assets->image(AssetPath("/broken.png")));
    checked(renderer->start_frame());
    select("internal");
    EXPECT_FALSE(painter->render_planet_horizon(1.0f, {WIDTH, HEIGHT}, sky));
    EXPECT_EQ(pixels(), std::vector<Pixel>(WIDTH * HEIGHT, black));

    auto disabled = std::make_shared<SkyRenderDefinition>();
    disabled->settings = json(R"({"planetHorizon":{"scale":0}})");
    disabled->parameters.horizonImages = sky.definition->parameters.horizonImages;
    sky.definition = std::move(disabled);
    EXPECT_EQ(draw(), std::vector<Pixel>(WIDTH * HEIGHT, black));
}

class SkyFieldRegression : public VulkanRendererRegression {
    static bool expect_(bool success, std::string_view message,
                        std::source_location where = std::source_location::current()) {
        if (!success)
            ADD_FAILURE_AT(where.file_name(), static_cast<int>(where.line())) << message;
        return success;
    }

    void TestBody() override {
        RandomService random(0);
        auto directory = checked(File::temporary_directory(random));
        auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
        auto overlay = File::relative_to(directory, "assets");
        checked(File::create_directory(overlay));
        auto writeAsset = [&](String const& name, String const& text) {
            checked(File::write_file(text, File::relative_to(overlay, name)));
        };
        auto writePng = [&](String const& name, Image const& image) {
            Buffer buffer;
            checked(image.write_png(logger, buffer));
            checked(File::write_file(buffer.take_data(), File::relative_to(overlay, name)));
        };
        writeAsset("preload.config", "[]");
        writeAsset("rendering.config", R"({"textureTimeout":600000})");
        writeAsset("red_stars.frames", R"({"frameList":{"0":[0,0,4,4]}})");
        writeAsset("new_stars.frames", R"({"frameList":{"0":[0,0,4,4],"1":[4,0,8,4]}})");
        writePng("red_stars.png", Image::filled({4, 4}, {255, 0, 0, 255}));
        auto newStars = Image::filled({8, 4}, {0, 255, 0, 255});
        checked(newStars.fill_rect({4, 0}, {4, 4}, Vec4B(0, 0, 255, 255)));
        writePng("new_stars.png", newStars);
        writePng("debris.png", Image::filled({4, 4}, {0, 255, 255, 255}));

        Root::Settings settings{};
        settings.assetSources = {overlay};
        settings.assetsSettings.workerPoolSize = 0;
        settings.assetsSettings.allowRemoteAssets = false;
        settings.defaultConfiguration = JsonObject{};
        settings.storageDirectory = File::relative_to(directory, "storage");
        settings.logLevel = LogLevel::Error;
        auto root = checked(Root::create(std::move(settings)));
        auto painter = checked(EnvironmentPainter::create(*root, renderer));

        auto makeSky = [](Json config, String path, std::size_t frameCount) {
            auto definition = std::make_shared<SkyRenderDefinition>();
            definition->settings = std::move(config);
            definition->parameters.seed = 177;
            definition->starList.emplace_back(std::move(path));
            definition->starFrames = frameCount;
            SkyRenderData sky{};
            sky.definition = std::move(definition);
            sky.type = SkyType::Atmospheric;
            sky.skyAlpha = 1.0f;
            return sky;
        };
        auto original = makeSky(json(R"({
      "stars":{"cellSize":16,"cellCount":[4,4],"screenBuffer":4,"twinkleMin":0,"twinkleMax":0},
      "spaceDebrisFields":[{"cellSize":16,"cellCountRange":[0,0],"velocityRange":[0,0],"angularVelocityRange":[0,0],"list":["/debris.png"]}]
    })"),
                                "/red_stars.png", 1);
        auto changed = makeSky(json(R"({
      "stars":{"cellSize":16,"cellCount":[4,4],"screenBuffer":4,"twinkleMin":0,"twinkleMax":0},
      "debrisSkyTypes":["atmospheric"],
      "spaceDebrisFields":[{"cellSize":16,"cellCountRange":[3,3],"velocityRange":[0,0],"angularVelocityRange":[0,0],"list":["/debris.png"]}]
    })"),
                               "/new_stars.png", 2);
        auto draw = [&](SkyRenderData const& sky, bool debris, Vec2U size = {WIDTH, HEIGHT}) {
            checked(renderer->start_frame());
            select("internal");
            checked(painter->begin_frame());
            checked(painter->render_stars(1.0f, Vec2F(size), sky));
            if (debris)
                checked(painter->render_debris_fields(1.0f, Vec2F(size), sky));
            return pixels(size[0], size[1]);
        };

        Pixel const black{0, 0, 0, 255}, red{255, 0, 0, 255}, green{0, 255, 0, 255};
        Pixel const blue{0, 0, 255, 255}, cyan{0, 255, 255, 255};
        auto originalFrame = draw(original, true);
        expect_(std::ranges::count(originalFrame, red) > 0, "original star atlas is red");
        expect_(std::ranges::all_of(originalFrame,
                                    [&](Pixel const& p) { return p == red || p == black; }),
                "only original stars are visible");
        changed.dayLevel = 1.0f;
        auto daytime = draw(changed, true);
        if (!expect_(std::ranges::count(daytime, cyan) > 0,
                     "daytime must initialize and draw current debris"))
            return;
        expect_(std::ranges::all_of(daytime,
                                    [&](Pixel const& p) { return p == cyan || p == black; }),
                "daylight suppresses stars but not debris");

        changed.dayLevel = 0.0f;
        auto night = draw(changed, false);
        expect_(std::ranges::count(night, green) > 0, "new atlas frame zero");
        expect_(std::ranges::count(night, blue) > 0, "new atlas frame one");
        expect_(std::ranges::all_of(night,
                                    [&](Pixel const& p) {
                                        return p == green || p == blue || p == black;
                                    }),
                "night has no stale red atlas");
        changed.epochTime = 1.0;
        expect_(std::ranges::equal(originalFrame, night,
                                   [&](Pixel const& a, Pixel const& b) {
                                       return (a == red) == (b != black);
                                   }),
                "single and multi-frame stars consume the same random draws");
        auto nextFrame = draw(changed, false);
        expect_(std::ranges::equal(night, nextFrame,
                                   [&](Pixel const& before, Pixel const& after) {
                                       return after == (before == green  ? blue
                                                        : before == blue ? green
                                                                         : before);
                                   }),
                "all stars advance one atlas frame");
        changed.epochTime = -1.0;
        expect_(std::ranges::equal(draw(changed, false), nextFrame),
                "negative phase wraps to frame one");  // Finite phase below zero wraps safely.
        changed.epochTime = 0.0;

        auto rated = [&](Json rate, double time) {
            auto config = checked(
                changed.definition->settings.set_path("stars.animationRate", std::move(rate)));
            auto sky = makeSky(std::move(config), "/new_stars.png", 2);
            sky.epochTime = time;
            return sky;
        };
        auto frameZero = night;
        std::ranges::replace(frameZero, blue, green);
        auto frameOne = night;
        std::ranges::replace(frameOne, green, blue);
        for (double rate : {0.0, -1.0}) {
            auto stopped = rated(rate, 0.0);
            expect_(draw(stopped, false) == frameZero, "disabled animation holds frame zero");
            stopped.epochTime = 123.75;
            expect_(draw(stopped, false) == frameZero, "disabled stars keep their positions");
        }
        expect_(draw(rated(1, 1), false) == nextFrame, "explicit unit rate matches the default");
        auto fast = rated(2, 0.0);
        expect_(draw(fast, false) == frameZero, "rate scales each random phase offset");
        fast.epochTime = 0.5;
        expect_(draw(fast, false) == frameOne, "double speed advances in half a second");
        auto slow = rated(0.5, 1.0);
        expect_(draw(slow, false) == night, "half speed includes the starting frame offset");
        slow.epochTime = 2.0;
        expect_(draw(slow, false) == frameOne, "half speed advances after two seconds");

        auto rejectedRate = [&](SkyRenderData const& sky) {
            checked(renderer->start_frame());
            select("internal");
            checked(painter->begin_frame());
            auto result = painter->render_stars(1.0f, Vec2F(WIDTH, HEIGHT), sky);
            expect_(!result, "invalid star rate or overflowing phase must be rejected");
            pixels(WIDTH, HEIGHT);
        };
        volatile std::uint64_t invalid = 0x7ff8000000000001ull;
        rejectedRate(rated(std::bit_cast<double>(std::uint64_t(invalid)), 1));
        rejectedRate(rated(std::numeric_limits<double>::max(), 1));
        rejectedRate(rated(2, std::numeric_limits<double>::max()));
        expect_(draw(changed, false) == night, "a valid star field recovers after rejection");

        constexpr Vec2U SMALLER{80, 48};
        constexpr unsigned MARGIN_X = (WIDTH - SMALLER[0]) / 2,
                           MARGIN_Y = (HEIGHT - SMALLER[1]) / 2;
        resize(SMALLER);
        auto resized = draw(changed, false, SMALLER);
        for (unsigned y = 0; y < SMALLER[1]; ++y) {
            auto row = std::span(resized).subspan(y * SMALLER[0], SMALLER[0]);
            auto previousRow =
                std::span(night).subspan((y + MARGIN_Y) * WIDTH + MARGIN_X, SMALLER[0]);
            expect_(std::ranges::equal(row, previousRow),
                    std::format("centered row {} after resize", y));
        }

        // Keep the sky definition and paths identical. The first frame after reload must
        // replace both retained fields, even when the old TTL has not elapsed.
        auto before = draw(changed, true, SMALLER);
        writePng("new_stars.png", Image::filled({8, 4}, {255, 0, 0, 255}));
        writePng("debris.png", Image::filled({4, 4}, {255, 255, 0, 255}));
        writeAsset("rendering.config", R"({"textureTimeout":37})");
        checked(root->hot_reload());
        auto after = draw(changed, true, SMALLER);
        Pixel const yellow{255, 255, 0, 255};
        expect_(std::ranges::count(after, red) > 0 && std::ranges::count(after, yellow) > 0 &&
                    std::ranges::equal(before, after,
                                       [&](Pixel const& oldColor, Pixel const& newColor) {
                                           return newColor == (oldColor == cyan    ? yellow
                                                               : oldColor == black ? black
                                                                                   : red);
                                       }),
                "new star and debris pixels appear together without a stale frame");
        expect_(checked(painter->begin_frame()) == 37, "updated texture timeout");

        writeAsset("rendering.config", R"({"textureTimeout":false})");
        checked(root->hot_reload());
        expect_(!painter->begin_frame() && !painter->begin_frame(),
                "a failed timeout refresh must not fall back to the old value");
        writeAsset("rendering.config", R"({"textureTimeout":91})");
        checked(root->hot_reload());
        expect_(checked(painter->begin_frame()) == 91, "retry the failed timeout after repair");

        // The short view must show the center crop of a larger, equally seeded field.
        // Compensate for elapsed motion so both views have the same subpixel origin.
        auto moving = makeSky(json(R"({
          "spaceDebrisFields":[{"cellSize":8,"cellCountRange":[1,1],"velocityRange":[3,3],
            "angularVelocityRange":[0,0],"list":["/debris.png"]}]
        })"),
                              "/red_stars.png", 0);
        moving.starRotation = 1.2f;
        moving.starOffset = {0x1p31f, -0x1p31f};
        moving.epochTime = 0.25;
        constexpr Vec2U SQUARE{HEIGHT, HEIGHT}, WIDE{60, 16};
        resize(SQUARE);
        auto reference = draw(moving, true, SQUARE);
        moving.starOffset += Vec2F::filled(3.0f * 0x1p28f);
        moving.epochTime += 0x1p28;
        resize(WIDE);
        auto strip = draw(moving, true, WIDE);
        bool left = false, right = false;
        for (unsigned y = 0; y < WIDE[1]; ++y) {
            auto row = std::span(strip).subspan(y * WIDE[0], WIDE[0]);
            auto start = (y + (SQUARE[1] - WIDE[1]) / 2) * SQUARE[0] + (SQUARE[0] - WIDE[0]) / 2;
            expect_(std::ranges::equal(row, std::span(reference).subspan(start, WIDE[0])),
                    std::format("rotated moving debris crop at row {}", y));
            left |= std::ranges::count(row.first(8), yellow) != 0;
            right |= std::ranges::count(row.last(8), yellow) != 0;
        }
        expect_(left && right, "debris reaches both ends of the wide viewport");

        // The only sampled point is far outside the viewport, but its rotation is invalid.
        auto overflow = makeSky(json(R"({
          "spaceDebrisFields":[{"cellSize":65536,"cellCountRange":[1,1],"velocityRange":[0,0],
            "angularVelocityRange":[360,360],"list":["/debris.png"]}]
        })"),
                                "/red_stars.png", 0);
        overflow.starOffset = {32768, 32768};
        overflow.epochTime = std::numeric_limits<double>::max();
        checked(renderer->start_frame());
        select("internal");
        checked(painter->begin_frame());
        auto failed = painter->render_debris_fields(1.0f, Vec2F(WIDE), overflow);
        expect_(!failed &&
                    std::string_view(failed.error().what()).contains("Debris rotation overflow"),
                "offscreen debris still checks angular phase overflow");
        pixels(WIDE[0], WIDE[1]);
    }
};

auto const SKY_FIELD_REGISTRATION = [] {
    auto location = std::source_location::current();
    return std::ref(
        *testing::RegisterTest("SkyFieldRegression",
                               "StarAndDebrisFieldsFollowSnapshotAcrossDaylightAndResize", nullptr,
                               nullptr, location.file_name(), static_cast<int>(location.line()),
                               [] { return std::make_unique<SkyFieldRegression>().release(); }));
}();

TEST_F(VulkanRendererRegression, EnvironmentPreservesOrbiterOrderAndFlash) {
    TileTestAssets fixture;
    fixture.write_png(logger, "moon.png", Image::filled({8, 8}, {0, 255, 0, 255}));
    auto root = fixture.open_root();
    auto painter = checked(EnvironmentPainter::create(*root, renderer));
    auto definition = std::make_shared<SkyRenderDefinition>();
    definition->settings = json(R"({
        "satellite":{"area":[320,180],"planetScale":1,"moonScale":1},
        "spaceDebrisFields":[],
        "sun":{"image":"/moon.png","radius":300}
    })");
    auto& moon = definition->parameters.nearbyMoons.emplace_back();
    moon.position = {1, 1};
    moon.layers.emplace_back("/moon.png", 1.0f);
    SkyRenderData sky{};
    sky.definition = definition;
    sky.type = SkyType::Atmosphereless;
    sky.dayLength = 120;
    sky.dayLevel = 1;
    sky.topRectColor = sky.bottomRectColor = Color::rgb(0, 0, 255);
    sky.flashColor = Color::PALETTE_CLEAR;

    using Order = EnvironmentPainter::BackOrbiters;
    auto draw = [&](Order order) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render_environment({WIDTH, HEIGHT}, 1, 1, sky, order));
        return pixels();
    };
    expect_pixel(draw(Order::BehindHorizon), WIDTH, WIDTH / 2, HEIGHT / 2, {0, 0, 255, 255});
    expect_pixel(draw(Order::InFrontOfSky), WIDTH, WIDTH / 2, HEIGHT / 2, {0, 255, 0, 255});
    sky.flashColor = Color::rgb(255, 0, 0);
    expect_pixel(draw(Order::BehindHorizon), WIDTH, WIDTH / 2, HEIGHT / 2, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, FailedGlyphDoesNotLeakIntoTheNextLine) {
    TileTestAssets fixture;
    fixture.install_font();
    auto root = fixture.open_root();
    auto painter =
        checked(TextPainter::create(*root, renderer, checked(renderer->create_texture_group())));
    painter->set_font_size(20);
    painter->set_font_color(Vec4B::filled(255));
    checked(renderer->start_frame());
    select("internal");
    renderer->render(RenderQuad(RectF(0, 0, 4, 4), Vec4B::filled(255)));
    auto const prior = renderer->immediate_primitives().size();
    TextPositioning origin({8, 8});
    checked(painter->apply_commands("noshadow"));
    EXPECT_FALSE(painter->render_line("A☀", origin));
    EXPECT_EQ(renderer->immediate_primitives().size(), prior);
    checked(painter->apply_commands("shadow"));
    EXPECT_FALSE(painter->render_line("B☀", origin));
    checked(painter->render_line(" C", TextPositioning({48, 8})));
    EXPECT_EQ(renderer->immediate_primitives().size(), prior + 2);
    auto frame = pixels();
    expect_pixel(frame, WIDTH, 2, 2, {255, 255, 255, 255});
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 8; x < 48; ++x)
            EXPECT_EQ(frame[y * WIDTH + x][0], 0);
}

TEST_F(VulkanRendererRegression, ThreadedFailedGlyphPreservesEarlierDrawsAndTextStyles) {
    TileTestAssets fixture;
    fixture.install_font();
    auto root = fixture.open_root();
    MainThreadDispatcher dispatcher;
    auto threaded = std::make_shared<ThreadedRenderer>(renderer, dispatcher);
    auto group =
        checked(threaded->create_texture_group(TextureGroupSize::Small, TextureFiltering::Nearest));
    auto painter = checked(TextPainter::create(*root, threaded, std::move(group)));
    painter->set_font_size(20);
    painter->set_font_color({0, 255, 0, 255});
    checked(painter->apply_commands("noshadow,set"));
    painter->set_font_color(Vec4B::filled(255));

    checked(threaded->start_frame());
    ASSERT_TRUE(checked(threaded->switch_effect_config("internal")));
    threaded->render(RenderQuad(RectF(0, 0, 4, 4), Vec4B::filled(255)));
    // Cold B forces the frontend to capture any immediate primitives queued for A.
    EXPECT_FALSE(painter->render_line("^#ff0000,set;AB☀", TextPositioning({8, 8})));

    TextPositioning limited({48, 8});
    limited.charLimit = 1;
    checked(painter->render_line("C^#0000ff,set;X", limited));
    checked(painter->render_line("D", TextPositioning({64, 8})));
    checked(painter->render_line("^reset;E", TextPositioning({80, 8})));
    checked(threaded->finish_frame());
    auto ticket = threaded->frame_ticket();
    checked(threaded->consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded->retire(ticket));

    expect_pixel(frame, WIDTH, 2, 2, {255, 255, 255, 255});
    auto peak = [&](unsigned left, unsigned right) {
        Pixel rgb{};
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = left; x < right; ++x)
                for (unsigned c = 0; c < 3; ++c)
                    rgb[c] = std::max(rgb[c], frame[y * WIDTH + x][c]);
        return rgb;
    };
    EXPECT_EQ(peak(8, 48), Pixel{});
    for (auto white : {peak(48, 60), peak(64, 80)}) {
        EXPECT_GT(white[0], 0);
        EXPECT_EQ(white[0], white[1]);
        EXPECT_EQ(white[1], white[2]);
    }
    auto green = peak(80, WIDTH);
    EXPECT_EQ(green[0], 0);
    EXPECT_GT(green[1], 0);
    EXPECT_EQ(green[2], 0);
}

TEST_F(VulkanRendererRegression, GlyphGrowthStopsAtTheLastSafeBitmap) {
    TileTestAssets fixture;
    auto root = fixture.open_root();
    auto library = checked(FontLibrary::create());
    auto face =
        checked(Font::load(library, String(STAR_BUNDLED_FONTS "/font/spacemono/spacemono.woff2")));
    FontTextureGroup group(*root, checked(renderer->create_texture_group(TextureGroupSize::Small)));
    FontTextureGroup::FontSet fonts;
    checked(fonts.insert_or_assign("mono", face));
    checked(group.replace_fonts(std::move(fonts), "mono", "", ""));
    checked(renderer->start_frame());
    select("internal");
    auto glyph = [&](String const& syntax) {
        Directives directives(syntax);
        return checked(group.glyph_texture(U'A', 24, std::cref(directives),
                                           GlyphDirectivePolicy::Text)).get().texture;
    };
    auto plain = glyph("");
    auto doubled = glyph("?scalenearest=2");
    ASSERT_TRUE(plain && doubled);
    EXPECT_EQ(doubled->size(), plain->size() * 2u);
    auto limited = glyph("?scalenearest=2?scale=16?scalenearest=0.5");
    ASSERT_TRUE(limited);
    EXPECT_EQ(limited->size(), doubled->size());
    EXPECT_EQ(glyph("?scalebicubic=64;1")->size(), plain->size());
    EXPECT_EQ(glyph("?border=9;ff0000")->size(), plain->size());
    EXPECT_EQ(glyph("?border=1;ff0000")->size(), plain->size() + Vec2U::filled(2));
    renderer->render(RenderQuad(doubled, Vec2F(4, 8), 1.f, Vec4B::filled(255), 0.f));
    renderer->render(RenderQuad(limited, Vec2F(4 + WIDTH / 2, 8), 1.f, Vec4B::filled(255), 0.f));
    auto frame = pixels();
    bool visible = false;
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH / 2; ++x) {
            auto pixel = frame[y * WIDTH + x];
            visible |= pixel[0] != 0;
            EXPECT_EQ(pixel, frame[y * WIDTH + x + WIDTH / 2]);
        }
    EXPECT_TRUE(visible);
}

TEST_F(VulkanRendererRegression, GlyphCacheTracksCoverageAndSkipsEmptyBitmaps) {
    TileTestAssets fixture;
    auto root = fixture.open_root();
    auto library = checked(FontLibrary::create());
    auto face =
        checked(Font::load(library, String(STAR_BUNDLED_FONTS "/font/spacemono/spacemono.woff2")));
    FontTextureGroup group(*root, checked(renderer->create_texture_group(TextureGroupSize::Small)));
    FontTextureGroup::FontSet fonts;
    checked(fonts.insert_or_assign("mono", face));
    checked(group.replace_fonts(std::move(fonts), "mono", "", ""));
    checked(renderer->start_frame());
    select("internal");
    auto glyph = [&](char32_t c, unsigned size) {
        return checked(group.glyph_texture(c, size)).get().texture;
    };
    EXPECT_GT(checked(group.glyph_width(U' ', 24)), 0u);
    EXPECT_FALSE(glyph(U' ', 24));
    auto tiny = glyph(U'A', 0);
    EXPECT_EQ(tiny, glyph(U'A', 1));
    auto smooth = glyph(U'A', 24);
    face->set_alpha_threshold(128);
    auto binary = glyph(U'A', 24);
    ASSERT_NE(smooth, binary);
    group.cleanup(std::numeric_limits<std::int64_t>::max());
    EXPECT_EQ(binary, glyph(U'A', 24));
    group.cleanup(-1);
    EXPECT_NE(binary, glyph(U'A', 24));
    renderer->render(RenderQuad(smooth, Vec2F(8, 16), 1.f, Vec4B::filled(255), 0.f));
    renderer->render(RenderQuad(binary, Vec2F(56, 16), 1.f, Vec4B::filled(255), 0.f));
    auto image = pixels();
    bool antialiased = false;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH / 2; ++x) {
            auto value = image[y * WIDTH + x][0];
            antialiased |= value != 0 && value != 255;
            EXPECT_EQ(image[y * WIDTH + x + WIDTH / 2][0], value >= 128 ? 255 : 0);
        }
    }
    EXPECT_TRUE(antialiased);
}

}  // namespace
