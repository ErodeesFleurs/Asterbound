#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.animation;
import star.asset_path;
import star.asset_texture_group;
import star.buffer;
import star.byte_array;
import star.file;
import star.format;
import star.renderer;
import star.json;
import star.string;
import star.image;
import star.vector;
import star.rect;
import star.color;
import star.cellular_lighting;
import star.configuration;
import star.content_runtime;
import star.directives;
import star.drawable;
import star.drawable_painter;
import star.entity_rendering_types;
import star.game_types;
import star.line;
import star.material_types;
import star.particle;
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
TEST_F(VulkanRendererRegression, WorldLightFollowsGenerationAndPreviewWithoutNewBase) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_world_painter_assets(overlay);
    checked(File::write_file(String(R"({
      "liquidId":1,"name":"tint","tickDelta":1,"texture":"/tint.png","color":[255,255,255,0],
      "bottomLightMix":[28,100,190],"textureMovementFactor":0
    })"),
                             File::relative_to(overlay, "tint.liquid")));
    checked(File::write_file(String(R"({
      "liquidId":2,"name":"warm","tickDelta":1,"texture":"/tint.png","color":[255,255,255,0],
      "bottomLightMix":[240,20,45],"textureMovementFactor":0
    })"),
                             File::relative_to(overlay, "warm.liquid")));
    Buffer png;
    checked(Image::filled({1, 1}, Vec4B::filled(255)).write_png(logger, png));
    checked(File::write_file(png.take_data(), File::relative_to(overlay, "tint.png")));
    auto root = world_painter_test_root(directory, overlay);
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));

    constexpr Vec2I A{-4, 24}, B{2, 24};
    constexpr Vec2U LIGHT_SIZE{14, 10};
    constexpr Vec3B PREVIEW_COLOR{191, 64, 155};
    WorldRenderData frame;
    frame.geometry = WorldGeometry(128, 128);
    frame.tileMinPosition = {-24, 0};
    checked(frame.tiles.set_size({48, 48}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(air);
    auto tileAt = [&](Vec2I position) -> RenderTile& {
        auto index = position - frame.tileMinPosition;
        return frame.tiles(index.x(), index.y());
    };
    tileAt(A).liquidId = 1;
    tileAt(A).liquidLevel = 255;
    frame.skyRenderData.dayLevel = frame.skyRenderData.skyAlpha = 1;
    frame.skyRenderData.topRectColor = frame.skyRenderData.bottomRectColor = Color::PALETTE_BLACK;
    frame.skyRenderData.flashColor = Color::PALETTE_CLEAR;
    painter->camera().set_screen_size({WIDTH, HEIGHT});
    painter->set_camera_position(frame.geometry, {0, 24});
    for (auto site : {A, B}) {
        Particle marker;
        marker.type = Particle::Type::Ember;
        marker.layer = Particle::Layer::Front;
        marker.position = Vec2F(site) + Vec2F::filled(0.5f);
        marker.size = 6;
        frame.particles.push_back(std::move(marker));
    }

    auto baseColor = [](int x, int y) {
        return Vec3F(0.18f + x * 0.021f, 0.49f - x * 0.013f + y * 0.005f, 0.37f + y * 0.012f);
    };
    frame.lightMap = Lightmap(LIGHT_SIZE.x(), LIGHT_SIZE.y());
    for (unsigned y = 0; y < LIGHT_SIZE.y(); ++y)
        for (unsigned x = 0; x < LIGHT_SIZE.x(); ++x)
            checked(frame.lightMap.set(x, y, baseColor(x, y)));
    frame.lightMinPosition = {-7, 19};
    frame.lightMapRevision = LightmapRevision{1, 1};
    std::vector<float> const pristine(std::from_range, frame.lightMap.span());

    // Pixel centers are not texel centers. Evaluate separate cubic weights,
    // including neighboring base texels, the full liquid tint, and the origin.
    auto basis = [](double distance) {
        double d = std::abs(distance);
        if (d < 1.0)
            return (4.0 - 6.0 * d * d + 3.0 * d * d * d) / 6.0;
        return std::pow(std::max(2.0 - d, 0.0), 3.0) / 6.0;
    };
    std::array cool{28.0 / 255, 100.0 / 255, 190.0 / 255};
    auto expectedPixel = [&](Vec2U pixel, Vec2I origin, std::optional<Vec2I> preview,
                             bool previewLiquid, bool lit) {
        if (!lit)
            return Pixel{255, 255, 255, 255};
        // The publication straddles x=0 even when its left edge is closer one period away.
        double scale = TILE_PIXELS * painter->camera().pixel_ratio();
        double x = (pixel.x() + 0.5 - WIDTH / 2.0) / scale - origin.x() - 0.5;
        double y = (pixel.y() + 0.5 - HEIGHT / 2.0) / scale + 24 - origin.y() - 0.5;
        std::array<double, 3> rgb{};
        int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
        constexpr std::array WARM{240.0 / 255, 20.0 / 255, 45.0 / 255};
        for (int j = iy - 1; j <= iy + 2; ++j) {
            for (int i = ix - 1; i <= ix + 2; ++i) {
                auto index = Vec2I(std::clamp(i, 0, static_cast<int>(LIGHT_SIZE.x()) - 1),
                                   std::clamp(j, 0, static_cast<int>(LIGHT_SIZE.y()) - 1));
                auto site = origin + index;
                auto base = baseColor(index.x(), index.y());
                std::array<double, 3> texel{base.x(), base.y(), base.z()};
                if (preview == site)
                    for (unsigned c = 0; c != rgb.size(); ++c)
                        texel[c] = PREVIEW_COLOR[c] / 255.0;
                auto mean = (texel[0] + texel[1] + texel[2]) / 3;
                auto weight = basis(x - i) * basis(y - j);
                for (unsigned c = 0; c != rgb.size(); ++c) {
                    if (site.x() == A.x() || (site == B && previewLiquid)) {
                        auto const& tile = tileAt(site);
                        auto const& mix = tile.liquidId == 2 ? WARM : cool;
                        texel[c] *= 1 - (1 - mean) * (1 - mix[c]) * tile.liquidLevel / 255.0;
                    }
                    rgb[c] += texel[c] * weight;
                }
            }
        }
        return Pixel{quantize_byte(rgb[0]), quantize_byte(rgb[1]), quantize_byte(rgb[2]), 255};
    };
    auto draw = [&](std::string const& phase, bool fresh, bool lit,
                    std::optional<Vec2I> preview = {}, bool previewLiquid = false) {
        SCOPED_TRACE(phase);
        checked(renderer->start_frame());
        select("world");
        checked(
            painter->render(frame, [fresh] { return std::expected<bool, StarException>(fresh); }));
        select("interface");  // Present the world effect's main framebuffer.
        auto image = pixels();
        std::string receipt;
        for (auto site : {A, B}) {
            auto pixel =
                Vec2U(painter->camera().world_to_screen(Vec2F(site) + Vec2F::filled(0.5f)));
            expect_pixel(image, WIDTH, pixel.x(), pixel.y(),
                         expectedPixel(pixel, frame.lightMinPosition, preview, previewLiquid, lit),
                         2);
            auto value = image[pixel.y() * WIDTH + pixel.x()];
            receipt += std::format("{:02x}{:02x}{:02x} ", value[0], value[1], value[2]);
        }
        RecordProperty(phase, receipt);
        EXPECT_TRUE(std::ranges::equal(pristine, frame.lightMap.span()));
    };

    draw("base", true, true);
    draw("same_generation_idle", false, true);
    tileAt(A).liquidLevel = 64;
    draw("snapshot_lowered", false, true);
    tileAt(A).liquidId = 2;
    draw("snapshot_replaced", false, true);
    tileAt(A) = air;
    draw("snapshot_drained", false, true);
    tileAt(A).liquidId = 1;
    tileAt(A).liquidLevel = 255;
    draw("snapshot_refilled", false, true);
    frame.lightPreviews.push_back({{A.x() + 128, A.y()}, PREVIEW_COLOR, 0});
    draw("preview_a", false, true, A);
    frame.lightPreviews.front() = {B, PREVIEW_COLOR, 1};
    tileAt(B).liquidId = 1;
    tileAt(B).liquidLevel = 255;
    draw("preview_b", false, true, B, true);
    draw("preview_b_idle", false, true, B, true);
    // Vary levels inside a column and switch liquid IDs twice before the preview.
    for (int y = 22; y <= 26; ++y) {
        auto& tile = tileAt({A.x(), y});
        tile.liquidId = y == 25 ? 2 : 1;
        tile.liquidLevel = y == 24 ? 255 : 128;
    }
    draw("mixed_tint_runs", false, true, B, true);
    for (int y = 22; y <= 26; ++y)
        if (y != A.y())
            tileAt({A.x(), y}) = air;
    frame.lightPreviews.front().color.reset();
    draw("liquid_only", false, true, std::nullopt, true);
    frame.lightPreviews.clear();
    tileAt(B) = air;
    draw("preview_withdrawn", false, true);

    // Same tile, tint key and pristine lightmap. Only the liquid catalog changed.
    checked(File::write_file(String(R"({
      "liquidId":1,"name":"tint","tickDelta":1,"texture":"/tint.png","color":[255,255,255,0],
      "bottomLightMix":[255,5,10],"textureMovementFactor":0
    })"),
                             File::relative_to(overlay, "tint.liquid")));
    checked(root->hot_reload());
    cool = {1.0, 5.0 / 255, 10.0 / 255};
    draw("reloaded_tint", false, true);

    frame.isFullbright = true;
    draw("fullbright", false, false);
    frame.isFullbright = false;
    frame.lightMapRevision.reset();  // Retire the generation, not its allocated pixels.
    draw("exit_fullbright_pending", false, false);
    frame.lightMapRevision = LightmapRevision{1, 2};
    draw("relit_before_stop", true, true);
    frame.lightMapRevision.reset();
    draw("first_frame_after_stop", false, false);
    frame.geometry = WorldGeometry(96, 128);
    painter->set_camera_position(frame.geometry, {0, 24});
    draw("replacement_before_first_publication", false, false);
    frame.lightMinPosition = {-9, 18};
    frame.lightMapRevision = LightmapRevision{2, 1};
    draw("replacement_shifted_origin", true, true);

    frame.geometry = WorldGeometry(16, 128);
    frame.tileMinPosition = {-8, 0};
    frame.tiles.fill(air);
    tileAt(A).liquidId = 1;
    tileAt(A).liquidLevel = 255;
    painter->set_camera_position(frame.geometry, {0, 24});
    frame.lightMapRevision = LightmapRevision{3, 1};
    draw("narrow_previous_publication", true, true);
    tileAt(A).liquidLevel = 96;
    draw("narrow_snapshot_lowered", false, true);
}

TEST_F(VulkanRendererRegression, EmberComputeMatchesOrderedQuadsThroughThreadedFrames) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    std::vector<EmberPose> poses;
    for (unsigned i = 0; i < 2049; ++i)
        poses.push_back({{float(i % 47) - 23, float((i / 47) % 31) - 15},
                         i % 2 ? -2.f : 3.f,
                         Vec4B(i % 256, 64, 255 - i % 256, 120),
                         i % 2});
    poses.back() = {{0, 0}, 4.f, {255, 0, 0, 255}, 0};
    auto paint = [&](bool gpu, bool measure = false) {
        checked(threaded.start_frame());
        checked(threaded.switch_effect_config("world"));
        using Clock = std::chrono::steady_clock;
        auto start = Clock::now();
        if (gpu)
            checked(threaded.render_embers(poses, {48, 32}, 2.f, 1.5f));
        else
            checked(threaded.Renderer::render_embers(poses, {48, 32}, 2.f, 1.5f));
        checked(threaded.switch_effect_config("interface"));
        checked(threaded.finish_frame());
        auto ticket = threaded.frame_ticket();
        checked(threaded.consume_frame(ticket));
        if (measure)
            std::fprintf(stderr, "ember_gpu=%d cpu_us=%.3f\n", int(gpu),
                         std::chrono::duration<double, std::micro>(Clock::now() - start).count());
        auto image = present_pixels();
        checked(threaded.retire(ticket));
        return image;
    };
    auto reference = paint(false);
    expect_pixel(reference, WIDTH, 48, 32, {255, 0, 0, 255});
    EXPECT_EQ(paint(true), reference);
    if (vk.computeQueue)
        EXPECT_EQ(vk.dispatches, 1u);
    if (std::getenv("ASTERBOUND_VK_STATS"))
        for (unsigned i = 0; i < 24; ++i)
            EXPECT_EQ(paint(i % 2, true), reference);
    poses.resize(511);
    poses.back().offset = {-24, 0};
    EXPECT_EQ(paint(true), paint(false));
}

TEST_F(VulkanRendererRegression, ParticleLayersKeepSubmissionOrderAndWrappedGeometry) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_world_painter_assets(overlay);
    checked(File::write_file(String(R"({"frameList":{"0":[0,0,8,4]}})"),
                             File::relative_to(overlay, "particle.frames")));
    Buffer png;
    auto sprite = Image::filled({8, 4}, {255, 255, 255, 255});
    for (unsigned y = 0; y < sprite.height(); ++y)
        checked(sprite.set_rgb(1, y, {0, 255, 0, 255}));
    checked(sprite.write_png(logger, png));
    checked(File::write_file(png.take_data(), File::relative_to(overlay, "particle.png")));
    auto root = world_painter_test_root(directory, overlay);
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    painter->camera().set_screen_size({WIDTH, HEIGHT});
    painter->set_camera_position(frame.geometry, {0, 24});
    using Layer = Particle::Layer;
    using Type = Particle::Type;
    auto particle = [](Type type, Layer layer, Vec2F position, float size, Color color) {
        Particle value;
        value.type = type;
        value.layer = layer;
        value.position = position;
        value.size = size;
        value.color = color;
        return value;
    };
    Vec2F const wrapped{127, 24};  // x = 40, y = 32 in the viewport.
    auto ember = [&](Layer layer, float size, Color color) {
        return particle(Type::Ember, layer, wrapped, size, color);
    };
    auto const red = Color::rgb(255, 0, 0);
    auto const orange = Color::rgb(255, 128, 0);
    auto const green = Color::rgb(0, 255, 0);
    auto const cyan = Color::rgb(0, 255, 255);
    auto const blue = Color::rgb(0, 0, 255);
    auto const white = Color::PALETTE_WHITE;
    frame.particles = {ember(Layer::Front, 16, blue),  ember(Layer::Middle, 24, green),
                       ember(Layer::Back, 36, red),    ember(Layer::Front, 8, white),
                       ember(Layer::Back, 32, orange), ember(Layer::Middle, 20, cyan)};
    auto texture = particle(Type::Textured, Layer::Middle, {123.5f, 21.5f}, 1, white);
    texture.image = AssetPath("/particle.png");
    frame.particles.push_back(std::move(texture));
    auto bordered = particle(Type::Textured, Layer::Front, {3, 21}, 1, white);
    bordered.image = AssetPath("/particle.png");
    bordered.flip = true;
    bordered.directives = DirectivesGroup(String("?border=1;ff0000"));
    frame.particles.push_back(std::move(bordered));
    auto animated = particle(Type::Animated, Layer::Front, {2, 24}, 1, Color::rgb(128, 0, 255));
    animated.animation =
        checked(Animation::create(*root, json(R"({"frames":"/particle.png","offset":[2,1]})")));
    frame.particles.push_back(std::move(animated));
    auto streak = particle(Type::Streak, Layer::Back, {4.5f, 22}, 4, Color::rgb(255, 0, 255));
    streak.velocity = {1, 0};
    streak.length = 8;
    frame.particles.push_back(std::move(streak));
    auto rich = particle(Type::Text, Layer::Front, {3.25f, 27}, 1, white);
    rich.string = "^font=pixelhobo,#00ff00;X";
    frame.particles.push_back(std::move(rich));
    auto text = particle(Type::Text, Layer::Front, {124.75f, 27}, 1, white);
    text.string = "X";
    frame.particles.push_back(std::move(text));
    auto outside = particle(Type::Textured, Layer::Back, {112, 24}, 1, white);
    outside.image = AssetPath("/not-visible.png");  // Must be culled before asset access.
    frame.particles.push_back(std::move(outside));
    std::array<std::pair<unsigned, Color>, 6> const rings{
        {{18, red}, {16, orange}, {12, green}, {10, cyan}, {8, blue}, {4, white}}};

    checked(renderer->load_config(json(R"({})")));
    std::vector<Pixel> firstFrame;
    for (unsigned pass = 0; pass != 2; ++pass) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render(frame, {}));
        auto image = pixels();
        // The complete row checks all six nested edges and the topmost color
        // at every overlap, independent of the interleaved source order.
        for (unsigned x = 0; x < WIDTH; ++x) {
            Color expected = Color::PALETTE_BLACK;
            for (auto const& [radius, color] : rings) {
                if (x >= 40 - radius && x < 40 + radius)
                    expected = color;
            }
            auto rgba = expected.to_rgba();
            expect_pixel(image, WIDTH, x, 32, {rgba[0], rgba[1], rgba[2], rgba[3]}, 0);
        }
        expect_pixel(image, WIDTH, 8, 10, {255, 255, 255, 255}, 0);
        expect_pixel(image, WIDTH, 9, 10, {0, 255, 0, 255}, 0);
        // Border growth preserves the center and the green stripe flips to the right.
        expect_pixel(image, WIDTH, 66, 8, {0, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 67, 8, {255, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 69, 8, {255, 255, 255, 255}, 0);
        expect_pixel(image, WIDTH, 74, 8, {0, 255, 0, 255}, 0);
        expect_pixel(image, WIDTH, 76, 8, {255, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 77, 8, {0, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 16, 12, {0, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 76, 38, {128, 0, 255, 255}, 0);
        expect_pixel(image, WIDTH, 84, 40, {0, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 64, 32, {0, 0, 0, 255}, 0);  // Untranslated animation anchor.
        expect_pixel(image, WIDTH, 76, 14, {255, 0, 255, 255}, 0);
        expect_pixel(image, WIDTH, 84, 16, {0, 0, 0, 255}, 0);
        auto textRegion = std::span(image).subspan(51 * WIDTH, 12 * WIDTH);
        EXPECT_TRUE(
            std::ranges::any_of(textRegion, [](Pixel const& pixel) { return pixel[0] != 0; }));
        // The same glyph with inline color must not tint the following plain particle.
        for (unsigned y = 51; y < 63; ++y) {
            for (unsigned x = 16; x < 28; ++x) {
                auto const& plain = image[y * WIDTH + x];
                auto const& tinted = image[y * WIDTH + x + 52];
                EXPECT_EQ(plain[0], plain[1]);
                EXPECT_EQ(tinted[0], 0);
                EXPECT_EQ(tinted[1], plain[1]);
            }
        }
        if (pass == 0)
            firstFrame = std::move(image);
        else
            EXPECT_EQ(firstFrame, image);
    }

    // Every visible particle below has its anchor beyond the eight-pixel padding.
    frame.particles.clear();
    frame.particles.push_back(particle(Type::Ember, Layer::Back, {120.5f, 25}, 32, red));
    auto longTrail = particle(Type::Streak, Layer::Middle, {7.5f, 21}, 4, cyan);
    longTrail.velocity = {1, 0};
    longTrail.length = 28;
    frame.particles.push_back(std::move(longTrail));
    auto wideTrail = particle(Type::Streak, Layer::Front, {1, 18.5f}, 28, blue);
    wideTrail.velocity = {1, 0};
    wideTrail.length = 16;
    frame.particles.push_back(std::move(wideTrail));
    auto scaled = particle(Type::Textured, Layer::Front, {7.5f, 24.5f}, 4, white);
    scaled.image = AssetPath("/particle.png");
    frame.particles.push_back(std::move(scaled));
    auto shifted = particle(Type::Animated, Layer::Front, {118, 23.5f}, 2, white);
    shifted.animation = checked(Animation::create(
        *root, json(R"({"frames":"/particle.png","offset":[-3,-1],"angle":1.5707963267948966})")));
    shifted.flip = true;
    shifted.rotation = std::numbers::pi_v<float> / 2;
    frame.particles.push_back(std::move(shifted));
    auto distant = particle(Type::Animated, Layer::Back, {112, 24}, 1, white);
    distant.animation = checked(Animation::create(*root, json(R"({"frames":"/not-visible.png"})")));
    frame.particles.push_back(std::move(distant));
    frame.particles.push_back(particle(Type::Animated, Layer::Front, {0, 24}, 1, white));
    auto clipped = particle(Type::Text, Layer::Front, {120.5f, 27.5f}, 1, white);
    clipped.string = "XXXXXXXX";
    frame.particles.push_back(std::move(clipped));

    checked(renderer->start_frame());
    select("internal");
    checked(painter->render(frame, {}));
    auto image = pixels();
    expect_pixel(image, WIDTH, 3, 40, {255, 0, 0, 255}, 0);
    expect_pixel(image, WIDTH, 4, 40, {0, 0, 0, 255}, 0);
    expect_pixel(image, WIDTH, 79, 8, {0, 0, 0, 255}, 0);
    expect_pixel(image, WIDTH, 80, 8, {0, 255, 255, 255}, 0);
    expect_pixel(image, WIDTH, 44, 1, {0, 0, 255, 255}, 0);
    expect_pixel(image, WIDTH, 44, 2, {0, 0, 0, 255}, 0);
    expect_pixel(image, WIDTH, 92, 36, {255, 255, 255, 255}, 0);
    // Rotation, flip, rotation and scaling move (-3,-1) to (6,-2), mirroring the stripe.
    expect_pixel(image, WIDTH, 16, 12, {255, 255, 255, 255}, 0);
    expect_pixel(image, WIDTH, 20, 12, {0, 255, 0, 255}, 0);
    expect_pixel(image, WIDTH, 48, 32, {0, 0, 0, 255}, 0);  // Not yet initialized.
    EXPECT_TRUE(std::ranges::any_of(std::span(image).subspan(57 * WIDTH),
                                    [](Pixel const& pixel) { return pixel[1] != 0; }));
}

TEST_F(VulkanRendererRegression, DenseVisibilityTracksZoomAndWrappedReentry) {
    TileTestAssets assets;
    write_world_painter_assets(assets.directory());
    assets.write_asset("wall.material", R"({
      "materialId":1, "materialName":"wall", "category":"test",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/wall.config", "renderParameters":{}
    })");
    assets.write_asset("wall.config", R"({
      "texture":"/wall.png", "representativePiece":"body", "rules":{},
      "pieces":{"body":{"textureSize":[8,8],"texturePosition":[0,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["body",[0,0]]]}]]]
    })");
    assets.write_png(logger, "wall.png", Image::filled({8, 8}, {0, 0, 255, 255}));
    assets.write_png(logger, "marker.png", Image::filled({8, 8}, Vec4B::filled(255)));
    auto root = assets.open_root();
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    checked(renderer->load_config(json(R"({})")));
    painter->camera().set_screen_size({WIDTH, HEIGHT});
    WorldRenderData frame{};
    frame.geometry = WorldGeometry(256, 256);
    frame.isFullbright = true;
    frame.skyRenderData.dayLevel = frame.skyRenderData.skyAlpha = 1;
    frame.skyRenderData.topRectColor = frame.skyRenderData.bottomRectColor = Color::PALETTE_BLACK;
    frame.skyRenderData.flashColor = Color::PALETTE_CLEAR;
    frame.tileMinPosition = {-64, 64};
    checked(frame.tiles.set_size({128, 128}));
    RenderTile wall{};
    wall.foreground = EMPTY_MATERIAL_ID;
    wall.background = 1;
    wall.foregroundMod = wall.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(wall);

    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    auto marker = checked(Drawable::make_image(*metadata, "/marker.png", 1.f / TILE_PIXELS, false,
                                               {}, Color::rgb(255, 0, 0)));
    frame.entityDrawables.resize(4096);
    for (unsigned i = 0; i < frame.entityDrawables.size(); ++i) {
        marker.position = {float(2 * (i % 64) + 1), float(2 * (i / 64) + 65)};
        frame.entityDrawables[i].layers.append(RENDER_LAYER_PLAYER, Drawable(marker));
    }
    // Same path, different transform. The anchor is clipped at high zoom;
    // only the transformed sprite enters through the wrapped left edge.
    marker.position = {254, 128};
    marker.image_part().transformation.translate({1, 0});
    marker.color = Color::rgb(0, 255, 0);
    frame.entityDrawables.back().layers.append(RENDER_LAYER_PLAYER, std::move(marker));
    using Clock = std::chrono::steady_clock;
    auto paint = [&](float ratio, float x, bool measure = false) {
        painter->camera().set_pixel_ratio(ratio);
        painter->set_camera_position(frame.geometry, {x, 128});
        checked(renderer->start_frame());
        select("internal");
        auto start = measure ? Clock::now() : Clock::time_point{};
        checked(painter->render(frame, {}));
        checked(renderer->finish_frame());
        if (measure) {
            auto elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start);
            std::fprintf(stderr, "dense_zoom=%g cpu_us=%.3f\n", ratio, elapsed.count());
        }
        return present_pixels();
    };
    for (float zoom : {0.125f, 1.f, 8.f}) {
        SCOPED_TRACE(zoom);
        auto initial = paint(zoom, 0);
        expect_pixel(initial, WIDTH, 47, 32, {0, 255, 0, 255});
        expect_pixel(initial, WIDTH, 48, 32, {0, 0, 255, 255});
        if (zoom <= 1)
            expect_pixel(initial, WIDTH, 48 + 8 * zoom, 32 + 8 * zoom, {255, 0, 0, 255});
        auto away = paint(zoom, 8);
        expect_pixel(away, WIDTH, 47, 32, {0, 0, 255, 255});
        EXPECT_EQ(paint(zoom, 0), initial);
        if (std::getenv("ASTERBOUND_VK_STATS"))
            for (unsigned i = 0; i < 16; ++i)
                EXPECT_EQ(paint(zoom, 0, true), initial);
    }
    // An edit inside the same visible chunk set must invalidate its draw list.
    frame.tiles(64, 64).background = EMPTY_MATERIAL_ID;
    expect_pixel(paint(1, 0), WIDTH, 50, 34, {0, 0, 0, 255});
    frame.tiles(64, 64) = wall;
    expect_pixel(paint(1, 0), WIDTH, 50, 34, {0, 0, 255, 255});
}

TEST_F(VulkanRendererRegression, WorldBarsAndHighlightsPreserveLayerBoundaries) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_world_painter_assets(overlay);
    auto config = File::relative_to(overlay, "highlights.config");
    checked(File::write_file(String(R"({"highlightDirectives":{
        "interactive":{"underlay":"?multiply=0000ff","overlay":"?multiply=00ff00"},
        "interesting":{"overlay":"?multiply=ff0000"}}})"),
                             config));
    Buffer png;
    checked(Image::filled({8, 4}, {255, 255, 255, 255}).write_png(logger, png));
    checked(File::write_file(png.take_data(), File::relative_to(overlay, "marker.png")));
    auto root = world_painter_test_root(directory, overlay);
    auto makePainter = [&] {
        auto painter = checked(WorldPainter::create(*root));
        checked(painter->render_init(renderer));
        painter->camera().set_screen_size({WIDTH, HEIGHT});
        painter->camera().set_pixel_ratio(1.0f);
        painter->set_camera_position(WorldGeometry(128, 128), {32, 24});
        return painter;
    };
    auto painter = makePainter();
    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.isFullbright = true;
    frame.skyRenderData.dayLevel = frame.skyRenderData.skyAlpha = 1;
    frame.skyRenderData.topRectColor = frame.skyRenderData.bottomRectColor = Color::PALETTE_BLACK;
    frame.skyRenderData.flashColor = Color::PALETTE_CLEAR;
    checked(renderer->load_config(json(R"({})")));
    auto paint = [&] {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render(frame, {}));
        return pixels();
    };
    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    auto marker = [&](Vec2F pos) {
        return checked(Drawable::make_image(*metadata, AssetPath("/marker.png"), 1.f / TILE_PIXELS,
                                            false, pos));
    };

    // A one-tile extent vanishes if added to this float anchor before projection.
    // At 6.5 px/tile the anchor projects to x = -4 and two pixels remain in view.
    constexpr float ANCHOR = 16'777'240.f;
    frame.geometry = WorldGeometry(33'554'432, 128);
    painter->camera().set_pixel_ratio(6.5f / TILE_PIXELS);
    painter->set_camera_position(frame.geometry, {ANCHOR + 8, 24});
    frame.foregroundOverlays.push_back(
        Drawable::make_poly(PolyF(RectF(0, 0, 1, 1)), Color::rgb(0, 255, 0), {ANCHOR, 24}));
    frame.foregroundOverlays.push_back(marker({ANCHOR, 22}));
    auto large = paint();
    expect_pixel(large, WIDTH, 1, 33, {0, 255, 0, 255});
    expect_pixel(large, WIDTH, 3, 33, {0, 0, 0, 255});
    expect_pixel(large, WIDTH, 1, 19, {255, 255, 255, 255});
    expect_pixel(large, WIDTH, 3, 19, {0, 0, 0, 255});

    frame.foregroundOverlays.clear();
    frame.geometry = WorldGeometry(128, 128);
    painter->camera().set_pixel_ratio(1.0f);
    painter->set_camera_position(frame.geometry, {32, 24});
    // Same image and anchor: only the expanded pose crosses the left screen edge.
    frame.entityDrawables.resize(1);
    auto& sprites = frame.entityDrawables.front().layers;
    sprites.append(RENDER_LAYER_PLAYER, marker({24.5f, 26}));
    auto wide = marker({24.5f, 26});
    wide.image_part().transformation.scale(2.f);
    sprites.append(RENDER_LAYER_PLAYER, std::move(wide));
    auto posed = paint();
    expect_pixel(posed, WIDTH, 1, 49, {255, 255, 255, 255});
    expect_pixel(posed, WIDTH, 5, 49, {0, 0, 0, 255});
    frame.entityDrawables.clear();

    frame.entityDrawables.resize(2);
    frame.entityDrawables[0].highlightEffect = {EntityHighlightEffectType::Interactive, 1.f};
    frame.entityDrawables[0].layers.append(RENDER_LAYER_PLAYER, marker({31, 24}));
    frame.entityDrawables[1].highlightEffect = {EntityHighlightEffectType::Interesting, 1.f};
    frame.entityDrawables[1].layers.append(RENDER_LAYER_PLAYER, marker({31.5f, 24}));
    frame.entityDrawables[1].layers.append(RENDER_LAYER_OVERLAY,
                                           Drawable::make_poly(PolyF(RectF(0, 0, .5f, 1)),
                                                               Color::rgb(0, 0, 255), {30, 22}));
    frame.foregroundOverlays.push_back(marker({24.5f, 26}));
    frame.foregroundOverlays.push_back(marker({26, 23}));
    auto withoutBars = paint();
    {
        WorldFrames frames;
        auto frozen = checked(
            frames.publish({}, {painter->camera().render_transform(), PresentationContext(.25f, 7)},
                           [&](WorldRenderData& output) -> std::expected<void, StarException> {
                               output.geometry = frame.geometry;
                               output.isFullbright = true;
                               output.skyRenderData = frame.skyRenderData;
                               output.entityDrawables = frame.entityDrawables;
                               output.foregroundOverlays = frame.foregroundOverlays;
                               return {};
                           }));
        frames.reset();
        painter->set_camera_position(frame.geometry, {64, 24});
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render(*frozen, checked(root->configuration())->snapshot()));
        EXPECT_EQ(pixels(), withoutBars);
        EXPECT_EQ(painter->camera().center_world_position(), Vec2F(64, 24));
        painter->set_camera_position(frame.geometry, {32, 24});
    }
    expect_pixel(withoutBars, WIDTH, 41, 33, {0, 255, 0, 255});
    expect_pixel(withoutBars, WIDTH, 45, 33, {255, 0, 0, 255});
    expect_pixel(withoutBars, WIDTH, 25, 17, {0, 0, 0, 255});
    expect_pixel(withoutBars, WIDTH, 0, 49, {0, 0, 0, 255});
    expect_pixel(withoutBars, WIDTH, 4, 25, {255, 255, 255, 255});
    frame.overheadBars.emplace_back(std::nullopt, 1.f, Color::rgb(255, 128, 0), false);
    frame.overheadBars.back().entityPosition = {29, 22};
    frame.overheadBars.emplace_back(String("/marker.png"), 1.f, Color::rgb(255, 0, 255), false);
    frame.overheadBars.back().entityPosition = {29, 22};
    frame.overheadBars.emplace_back(std::nullopt, .5f, Color::rgb(0, 255, 255), false);
    frame.overheadBars.back().entityPosition = {25.5f, 21};
    auto withBars = paint();
    expect_pixel(withBars, WIDTH, 25, 17, {255, 128, 0, 255});
    expect_pixel(withBars, WIDTH, 33, 17, {0, 0, 255, 255});  // Overlay covers the first bar.
    expect_pixel(withBars, WIDTH, 25, 25, {255, 0, 255, 255});
    expect_pixel(withBars, WIDTH, 16, 24, {255, 255, 255, 255});  // Second bar's icon.
    expect_pixel(withBars, WIDTH, 3, 25, {0, 255, 255, 255});     // Partially visible fill.
    expect_pixel(withBars, WIDTH, 4, 25, {0, 0, 0, 255});         // Empty part hides white.
    frame.overheadBars.clear();
    EXPECT_EQ(paint(), withoutBars);

    // Out-of-range percentages extend the colored segment past either endpoint.
    // A detail-only bar still draws its icon but neither segment.
    frame.foregroundOverlays.push_back(marker({34, 22}));
    frame.overheadBars.emplace_back(std::nullopt, 1.5f, Color::rgb(255, 128, 0), false);
    frame.overheadBars.emplace_back(std::nullopt, -.5f, Color::rgb(0, 255, 255), false);
    frame.overheadBars.emplace_back(String("/marker.png"), 1.f, Color::rgb(255, 0, 255), true);
    for (auto& bar : frame.overheadBars)
        bar.entityPosition = {34, 21};
    auto extended = paint();
    expect_pixel(extended, WIDTH, 86, 9, {255, 128, 0, 255});
    expect_pixel(extended, WIDTH, 89, 9, {0, 0, 0, 255});
    expect_pixel(extended, WIDTH, 59, 17, {0, 255, 255, 255});
    expect_pixel(extended, WIDTH, 66, 17, {0, 0, 0, 255});
    expect_pixel(extended, WIDTH, 56, 24, {255, 255, 255, 255});
    expect_pixel(extended, WIDTH, 66, 25, {0, 0, 0, 255});
    frame.foregroundOverlays.pop_back();
    frame.overheadBars.clear();

    // Reuse this painter and its existing drawables, including both directive variants.
    Buffer replacement;
    checked(Image::filled({16, 4}, {73, 91, 127, 255}).write_png(logger, replacement));
    checked(File::write_file(replacement.take_data(), File::relative_to(overlay, "marker.png")));
    auto old = root->content().capture();
    checked(renderer->start_frame());
    select("internal");
    checked(painter->render(frame, [&]() -> std::expected<bool, StarException> {
        // Publish after culling metadata and tiles have been acquired, before
        // later layers resolve their texture paths and directive variants.
        checked(root->hot_reload());
        EXPECT_EQ(root->assets_generation(), old.publication());
        return true;
    }));
    EXPECT_EQ(pixels(), withoutBars);
    auto reloaded = paint();
    expect_pixel(reloaded, WIDTH, 41, 33, {0, 91, 0, 255});
    expect_pixel(reloaded, WIDTH, 45, 33, {73, 0, 0, 255});
    // Anchor x = -12: the old image was culled, but the new one reaches x = 4.
    expect_pixel(reloaded, WIDTH, 3, 49, {73, 91, 127, 255});
    expect_pixel(reloaded, WIDTH, 4, 49, {0, 0, 0, 255});
    {
        auto binding = old.bind();
        EXPECT_EQ(paint(), withoutBars);
    }
    EXPECT_EQ(paint(), reloaded);

    auto ledger = root->resource_ledger();
    EXPECT_GT(ledger->usage().textureBytes, 0u);
    painter->release_render_resources();
    EXPECT_FALSE(painter->tile_drawer());
    EXPECT_EQ(ledger->usage().textureBytes, 0u);
    checked(painter->render_init(renderer));
    EXPECT_TRUE(painter->tile_drawer());
    EXPECT_EQ(paint(), reloaded);

    auto expectFailure = [&] {
        checked(renderer->start_frame());
        select("internal");
        EXPECT_FALSE(painter->render(frame, {}));
        pixels();
    };
    auto rendering = checked(checked(root->assets())->json("/rendering.config"));
    auto writeRendering = [&](Json const& settings) {
        checked(File::write_file(checked(settings.repr(0, false)),
                                 File::relative_to(overlay, "rendering.config")));
    };
    // A bad reload cannot silently resume with stale settings on the next frame.
    writeRendering(checked(rendering.set("entityBarSize", false)));
    checked(root->hot_reload());
    expectFailure();
    expectFailure();

    // Replace one directive and remove another. A fullbright frame must not inspect
    // the light map multiplier, even when the particle and bar settings are refreshed.
    checked(File::write_file(String(R"({"highlightDirectives":{
        "interesting":{"overlay":"?multiply=0000ff"}}})"),
                             config));
    rendering = checked(rendering.set("entityBarOffset", json("[1,0]")));
    rendering = checked(rendering.set("lightMapMultiplier", false));
    writeRendering(rendering);
    checked(root->hot_reload());
    frame.overheadBars.emplace_back(std::nullopt, 1.f, Color::rgb(255, 128, 0), false);
    frame.overheadBars.back().entityPosition = {34, 21};
    auto refreshed = paint();
    expect_pixel(refreshed, WIDTH, 41, 33, {73, 91, 127, 255});
    expect_pixel(refreshed, WIDTH, 45, 33, {0, 0, 127, 255});
    expect_pixel(refreshed, WIDTH, 66, 9, {0, 0, 0, 255});
    expect_pixel(refreshed, WIDTH, 74, 9, {255, 128, 0, 255});
    frame.overheadBars.clear();

    writeRendering(checked(rendering.set("textParticleFontSize", false)));
    checked(root->hot_reload());
    expectFailure();
    writeRendering(rendering);
    checked(root->reload());
    expect_pixel(paint(), WIDTH, 45, 33, {0, 0, 127, 255});

    // Even an ordinary entity group must surface an invalid multiplier, but an empty scene
    // never needed that setting.
    checked(File::write_file(String(R"({"maxHighlightLevel":false,"highlightDirectives":{}})"),
                             config));
    checked(root->hot_reload());
    expectFailure();
    painter = makePainter();
    frame.entityDrawables.clear();
    frame.foregroundOverlays.clear();
    auto empty = paint();
    expect_pixel(empty, WIDTH, 45, 33, {0, 0, 0, 255});
    frame.entityDrawables.resize(1);
    frame.entityDrawables.front().layers.append(RENDER_LAYER_PLAYER, marker({31, 24}));
    expectFailure();
}

TEST_F(VulkanRendererRegression, RekeyedLayersPreserveOverlappingPixelsAndEntityOrder) {
    DrawablePainter painter(renderer, {});
    WorldRenderData frame;
    frame.entityDrawables.resize(2);
    FrameLayers<EntityDrawableGroup> routes;
    checked(renderer->load_config(json(R"({})")));
    solid("layers", R"({"includeVBTextures":false})");
    for (unsigned vehicleLayer : {10u, 30u, 5u}) {
        frame.prepare_frame();
        auto& first = frame.entityDrawables[0].layers;
        auto& second = frame.entityDrawables[1].layers;
        first.append(20u, Drawable::make_poly(PolyF(RectF(10, 10, 80, 50)), Color::rgb(0, 255, 0)));
        first.append(vehicleLayer,
                     Drawable::make_poly(PolyF(RectF(0, 0, WIDTH, HEIGHT)), Color::rgb(255, 0, 0)));
        second.append(20u,
                      Drawable::make_poly(PolyF(RectF(25, 20, 70, 40)), Color::rgb(0, 0, 255)));
        route_entity_drawables(routes, frame.entityDrawables);
        checked(renderer->start_frame());
        select("layers");
        for (auto const& [key, groups] : routes)
            for (auto const& group : groups)
                for (auto const& drawable : group.drawables.get())
                    checked(painter.draw_drawable_projected(drawable, drawable.position, 1, 1));
        auto image = pixels();
        Pixel const red{255, 0, 0, 255};
        expect_pixel(image, WIDTH, 5, 5, red);
        expect_pixel(image, WIDTH, 15, 15, vehicleLayer > 20u ? red : Pixel{0, 255, 0, 255});
        expect_pixel(image, WIDTH, 45, 32, vehicleLayer > 20u ? red : Pixel{0, 0, 255, 255});
    }
}

TEST_F(VulkanRendererRegression, ProjectedSpriteKeepsMirroredUvsAndEmission) {
    TileTestAssets assets;
    assets.write_png(logger, "sprite.png", Image::filled({7, 3}, Vec4B::filled(255)));
    auto root = assets.open_root();
    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    auto drawable = checked(Drawable::make_image(*metadata, "/sprite.png", 1.f, false, {}));
    auto& matrix = drawable.image_part().transformation;
    matrix.scale({-1.5f, 2.f});
    matrix[0][1] = 0.25f;
    matrix.translate({4, -1});
    auto original = drawable;
    DrawablePainter
        painter(renderer,
                std::make_shared<AssetTextureGroup>(*root,
                                                    checked(renderer->create_texture_group())));
    auto tint = Color::rgba(40, 80, 120, 200);
    using enum Drawable::SpriteEmission;
    for (auto emission : {FromFullbright, LightSource, IgnoreFullbright}) {
        for (bool bright : {false, true}) {
            drawable.spriteEmission = emission;
            drawable.fullbright = bright;
            checked(painter.draw_drawable_projected(drawable, {20, 10}, 2, 1, tint));
            auto& submitted = renderer->immediate_primitives();
            ASSERT_EQ(submitted.size(), 1u);
            auto const& quad = std::get<RenderQuad>(submitted.back());
            EXPECT_EQ(quad.a.screenCoordinate, Vec2F(28, 8));
            EXPECT_EQ(quad.b.screenCoordinate, Vec2F(7, 8));
            EXPECT_EQ(quad.c.screenCoordinate, Vec2F(8.5f, 20));
            EXPECT_EQ(quad.d.screenCoordinate, Vec2F(29.5f, 20));
            EXPECT_EQ(quad.b.textureCoordinate, Vec2F(7, 0));
            EXPECT_EQ(quad.d.textureCoordinate, Vec2F(0, 3));
            EXPECT_EQ(quad.c.color, tint.to_rgba());
            float expected =
                bright ? (emission == IgnoreFullbright ? 0.f : -RenderVertex::EMISSIVE_MAGNITUDE)
                       : (emission == LightSource ? RenderVertex::EMISSIVE_MAGNITUDE : 1.f);
            EXPECT_EQ(quad.a.param1, expected);
            EXPECT_EQ(drawable.image_part(), original.image_part());
            EXPECT_EQ(drawable.color, original.color);
            submitted.clear();
        }
    }
}

TEST_F(VulkanRendererRegression, ProjectedDrawableEdgesAndVertices) {
    DrawablePainter painter(renderer, {});
    RectF const viewport(0, 0, WIDTH, HEIGHT);
    auto const red = Color::rgb(255, 0, 0);
    auto const green = Color::rgb(0, 255, 0);
    auto const blue = Color::rgb(0, 0, 255);
    auto const yellow = Color::rgb(255, 255, 0);
    checked(renderer->load_config(json(R"({})")));
    solid("geometry", R"({"includeVBTextures":false})");

    for (float zoom : {1.0f, 2.0f}) {
        SCOPED_TRACE(testing::Message() << "zoom " << zoom);
        checked(renderer->start_frame());
        select("geometry");
        quad(WIDTH, HEIGHT, {0, 0, 0, 255});
        checked(renderer->flush());
        auto& submitted = renderer->immediate_primitives();
        ASSERT_TRUE(submitted.empty());
        auto stroke = [&](Vec2F start, Vec2F end, Color const& color, bool fullbright,
                          std::optional<Color> tail = {}, float width = 8.0f) {
            float scale = TILE_PIXELS * zoom;
            Drawable::LinePart part{Line2F({}, (end - start) / scale), width, tail};
            painter.draw_projected_line(part, color, fullbright, start, scale, zoom,
                                        std::cref(viewport));
        };
        // All three centerlines miss the viewport; the projected strokes do not.
        stroke({12, -1}, {72, -1}, red, false, blue);
        stroke({WIDTH + 1, 12}, {WIDTH + 1, 52}, green, true);
        stroke({30, HEIGHT + 1}, {70, HEIGHT + 11}, blue, false, {}, -8.0f);
        stroke({12, -1 - 4 * zoom}, {72, -1 - 4 * zoom}, red, true);
        stroke({-10, 20}, {-1, 20}, red, true);  // Broad bound overlaps, but the butt cap misses.
        stroke({-400, 20}, {-390, 20}, red, true);  // Fully outside even the broad bound.
        ASSERT_EQ(submitted.size(), 3u);
        auto const& gradient = std::get<RenderQuad>(submitted[0]);
        auto expectCorner = [](RenderVertex const& vertex, float x, float y) {
            EXPECT_FLOAT_EQ(vertex.screenCoordinate.x(), x);
            EXPECT_FLOAT_EQ(vertex.screenCoordinate.y(), y);
        };
        expectCorner(gradient.a, 12, -1 + 4 * zoom);
        expectCorner(gradient.b, 12, -1 - 4 * zoom);
        expectCorner(gradient.c, 72, -1 - 4 * zoom);
        expectCorner(gradient.d, 72, -1 + 4 * zoom);
        EXPECT_EQ(gradient.a.color, red.to_rgba());
        EXPECT_EQ(gradient.b.color, red.to_rgba());
        EXPECT_EQ(gradient.c.color, blue.to_rgba());
        EXPECT_EQ(gradient.d.color, blue.to_rgba());
        EXPECT_EQ(gradient.a.param1, 1.0f);
        EXPECT_EQ(std::get<RenderQuad>(submitted[1]).a.param1, 0.0f);

        auto polygon = Drawable::make_poly(PolyF{{-2, -2}, {3, -1}, {2, 2}, {-3, 1}}, yellow);
        polygon.fullbright = false;  // Polygons retain their historical fixed zero light parameter.
        checked(painter.draw_drawable_projected(polygon, {48, 34}, 4, zoom));
        ASSERT_EQ(submitted.size(), 4u);
        auto const& poly = std::get<RenderPoly>(submitted[3]);
        EXPECT_FALSE(poly.texture);
        std::array<Vec2F, 4> const expected{{{40, 26}, {60, 30}, {56, 42}, {36, 38}}};
        ASSERT_EQ(poly.vertexes.size(), expected.size());
        for (std::size_t i = 0; i != expected.size(); ++i) {
            EXPECT_EQ(poly.vertexes[i].screenCoordinate, expected[i]);
            EXPECT_EQ(poly.vertexes[i].textureCoordinate, Vec2F());
            EXPECT_EQ(poly.vertexes[i].color, yellow.to_rgba());
            EXPECT_EQ(poly.vertexes[i].param1, 0.0f);
        }
        auto image = pixels();
        expect_pixel(image, WIDTH, 42, 0, {125, 0, 130, 255});
        expect_pixel(image, WIDTH, 42, static_cast<unsigned>(4 * zoom - 1), {0, 0, 0, 255});
        expect_pixel(image, WIDTH, WIDTH - 1, 30, {0, 255, 0, 255});
        expect_pixel(image, WIDTH, 32, HEIGHT - 1, {0, 0, 255, 255});
        expect_pixel(image, WIDTH, 48, 34, {255, 255, 0, 255});
    }
}

}  // namespace
