#include <vulkan/vulkan.h>
#include "imgui.h"
#include "gtest/gtest.h"

import std;
import star.application;
import star.format;
import star.renderer;
import star.resource_budget;
import star.renderer_vulkan;
import star.texture_atlas;
import star.vulkan_output_shader;
import star.json;
import star.string;
import star.image;
import star.vector;
import star.rect;
import star.matrix3;
import star.configuration;
import star.list;
import star.main_thread_dispatcher;
import star.threaded_renderer;
import star.test_vulkan;

using namespace Star;
using namespace vulkan_test;

namespace {
double srgb_decode_reference(unsigned char byte) {
    double encoded = byte / 255.0;
    return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
}

double pq_reference(RgbF const& rgb, unsigned channel, double paperWhite) {
    constexpr double MATRIX[3][3] = {{0.627403895934699, 0.329283038377883, 0.043313065687418},
                                     {0.069097289358232, 0.919540395075459, 0.011362315566309},
                                     {0.016391438875150, 0.088013307877226, 0.895595253247624}};
    double luminance = 0.0;
    for (unsigned i = 0; i != rgb.size(); ++i)
        luminance += MATRIX[channel][i] * std::max(0.0, double(rgb[i])) * paperWhite;
    double p = std::pow(std::clamp(luminance / 10000.0, 0.0, 1.0), 2610.0 / 16384.0);
    return std::pow((3424.0 / 4096.0 + (2413.0 / 128.0) * p) / (1 + (2392.0 / 128.0) * p),
                    2523.0 / 32.0);
}

constexpr std::array<RgbF, 16> OUTPUT_SAMPLES{{{0.0f, 0.0f, 0.0f},
                                               {0.00001f, 0.00313f, 0.005f},
                                               {0.75f, 0.75f, 0.75f},
                                               {0.751f, 0.751f, 0.751f},
                                               {1.0f, 1.0f, 1.0f},
                                               {3.0f, 0.0f, 0.0f},
                                               {0.0f, 4.0f, 0.0f},
                                               {0.0f, 0.0f, 8.0f},
                                               {-0.25f, 0.03f, 0.1f},
                                               {49.25f, 49.25f, 49.25f},
                                               {200.0f, 50.0f, 5.0f},
                                               {65472.0f, 65504.0f, 65440.0f},
                                               {0.74951171875f, 0.25f, 0.5f},
                                               {0.75f, 0.25f, 0.5f},
                                               {0.75048828125f, 0.25f, 0.5f},
                                               {0.0f, 0.0f, 3.0f}}};
static_assert(WIDTH % OUTPUT_SAMPLES.size() == 0);

TEST_F(VulkanRendererRegression, UnsupportedOutputKeepsLastGoodModeAndFrame) {
    checked(renderer->load_config(json(R"({})")));
    solid("window", R"({"includeVBTextures":false})");
    RenderPreferences prefs;
    RenderOutputSettings previous{RenderOutputMode::Legacy, 1, 250, 900};
    checked(prefs.apply_output(*renderer, previous));
    auto saved = json(
        R"({"renderOutput":"hdr10","renderExposure":2,"hdrPaperWhite":250,"hdrPeakLuminance":900,"vsync":true,"renderFpsLimit":0})");
    checked(prefs.observe(saved));
    auto rejected = prefs.apply_output(*renderer, prefs.output);
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<OutputPreferenceRejected>());
    EXPECT_FALSE(prefs.outputNotice.empty());
    checked(prefs.observe(saved));
    EXPECT_EQ(prefs.output, previous);
    checked(prefs.apply_output(*renderer, prefs.output));
    checked(renderer->start_frame());
    select("window");
    pattern(WIDTH, HEIGHT);
    expect_pattern(pixels());
}

TEST_F(VulkanRendererRegression, OutputChangeInsideFrameIsNotAPreferenceRejection) {
    RenderPreferences prefs;
    checked(renderer->start_frame());
    auto rejected = prefs.apply_output(*renderer, {RenderOutputMode::Sdr});
    ASSERT_FALSE(rejected);
    EXPECT_FALSE(rejected.error().is<OutputPreferenceRejected>());
    EXPECT_TRUE(prefs.outputNotice.empty());
    quad(WIDTH, HEIGHT, {255, 0, 0, 255});
    expect_pixel(pixels(), WIDTH, 2, 2, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, NativeAllocationFailureCleansUpAndAllowsRecreation) {
    renderer.reset();
    // A fresh allocator cannot satisfy the first image with an existing block.
    // Fail every native attempt, including VMA's smaller-block and memory-type fallbacks.
    vk.failDeviceAllocations = true;
    auto failed = VulkanRenderer::create(logger, *window, false);
    vk.failDeviceAllocations = false;
    ASSERT_GT(vk.failedDeviceAllocations, 0u);
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<RendererException>());
    EXPECT_TRUE(std::string_view(failed.error().what()).starts_with("(VulkanAllocationFailure)"))
        << failed.error().what();
    EXPECT_EQ(vk.device, VK_NULL_HANDLE);
    EXPECT_EQ(vk.messenger, VK_NULL_HANDLE);

    renderer = checked(VulkanRenderer::create(logger, *window, false));
    checked(renderer->set_screen_size({WIDTH, HEIGHT}));
    checked(renderer->start_frame());
    quad(WIDTH, HEIGHT, {255, 0, 0, 255});
    expect_pixel(pixels(), WIDTH, 2, 2, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, DeviceSamplersPreserveSamplingAndRetry) {
    using TA = TextureAddressing;
    using TF = TextureFiltering;
    constexpr std::array MODES{std::pair{TA::Clamp, TF::Nearest}, std::pair{TA::Wrap, TF::Nearest},
                               std::pair{TA::Clamp, TF::Linear}, std::pair{TA::Wrap, TF::Linear}};
    constexpr std::array<std::array<unsigned char, 3>, 4> EXPECTED{{
        {0, 255, 255},
        {0, 0, 0},
        {64, 255, 255},
        {64, 64, 128},
    }};
    constexpr unsigned STRIPE = WIDTH / MODES.size();
    Image image(2, 2);
    for (unsigned y = 0; y < 2; ++y)
        for (unsigned x = 0; x < 2; ++x)
            image.set32(x, y, Vec4B(x * 255, y * 255, 73, 255));

    for (unsigned generation = 0; generation < 2; ++generation) {
        SCOPED_TRACE(generation);
        EXPECT_EQ(vk.createdSamplers, generation * 4 + 1);
        vk.failNextSampler = true;
        auto failed = renderer->create_texture(image, TA::Wrap, TF::Linear);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(
            std::string_view(failed.error().what()).starts_with("(VulkanAllocationFailure)"))
            << failed.error().what();
        EXPECT_EQ(vk.failedSamplers, generation + 1);

        for (unsigned repeat = 0; repeat < 64; ++repeat)
            for (auto [addressing, filtering] : MODES)
                checked(renderer->create_texture(image, addressing, filtering));

        renderer->set_multi_texturing_enabled(false);
        effect("samplerPixels", json("{}"), R"(
            float stripe = fract(uv.x * 4.0);
            float coord = stripe < 0.333333 ? 0.375 : stripe < 0.666667 ? 1.375 : 1.0;
            outColor = texture(texture0, vec2(coord));
        )");
        checked(renderer->start_frame());
        select("samplerPixels");
        TexturePtr retained;
        for (unsigned mode = 0; mode < MODES.size(); ++mode) {
            auto [addressing, filtering] = MODES[mode];
            retained = checked(renderer->create_texture(image, addressing, filtering));
            renderer->render(
                RenderQuad(retained, RectF(mode * STRIPE, 0, (mode + 1) * STRIPE, HEIGHT)));
        }
        auto frame = pixels();
        for (unsigned mode = 0; mode < EXPECTED.size(); ++mode) {
            for (unsigned sample = 0; sample < EXPECTED[mode].size(); ++sample) {
                auto value = EXPECTED[mode][sample];
                unsigned x = mode * STRIPE + (2 * sample + 1) * STRIPE / 6;
                expect_pixel(frame, WIDTH, x, HEIGHT / 2, {value, value, 73, 255});
            }
        }

        EXPECT_EQ(vk.createdSamplers, (generation + 1) * 4);
        renderer.reset();
        EXPECT_NE(vk.device, VK_NULL_HANDLE);  // The outstanding image still owns the device.
        EXPECT_EQ(vk.destroyedSamplers, generation * 4);
        retained.reset();
        EXPECT_EQ(vk.device, VK_NULL_HANDLE);
        EXPECT_EQ(vk.destroyedSamplers, (generation + 1) * 4);
        if (generation == 0) {
            renderer = checked(VulkanRenderer::create(logger, *window, false));
            checked(renderer->set_screen_size({WIDTH, HEIGHT}));
        }
    }
}

TEST_F(VulkanRendererRegression, NativeReadbackReturnsCoherentRgbaPixels) {
    checked(renderer->load_config(json(R"({})")));
    solid("window", R"({"includeVBTextures":false})");
    checked(renderer->start_frame());
    select("window");
    pattern(WIDTH, HEIGHT);
    checked(renderer->finish_frame());
    ImDrawData empty;
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    auto image = checked(native.capture_frame(empty, {WIDTH, HEIGHT}));
    ASSERT_EQ(image.size(), Vec2U(WIDTH, HEIGHT));
    EXPECT_EQ(image.get32(WIDTH / 4, HEIGHT / 4), Vec4B(255, 0, 0, 255));
    EXPECT_EQ(image.get32(WIDTH * 3 / 4, HEIGHT / 4), Vec4B(0, 255, 0, 255));
    EXPECT_EQ(image.get32(WIDTH * 3 / 4, HEIGHT * 3 / 4), Vec4B(0, 0, 255, 255));
}

TEST_F(VulkanRendererRegression, UploadWrapAndSpillKeepEarlierDrawsAndDynamicUniforms) {
    effect("shade", json(R"({"includeVBTextures":false,
        "effectParameters":{"amount":{"uniform":"amount","type":"float","default":1.0}}})"),
           "outColor = vec4(amount, 0, 1.0 - amount, 1);");
    // More than one ring of uploads in a single command buffer. Alternate
    // large and small frames to reuse both command slots and wrap the cursor.
    constexpr unsigned STRIPE = WIDTH / 4;
    for (unsigned round = 0; round < 6; ++round) {
        SCOPED_TRACE(round);
        checked(renderer->start_frame());
        auto size = round % 2 ? Vec2U(512, 512) : Vec2U(1024, 1025);
        for (unsigned i = 0; i < 2; ++i) {
            bool green = (round + i) % 2;
            auto texture = checked(renderer->create_texture(
                Image::filled(size, green ? Vec4B(0, 255, 0, 255) : Vec4B(255, 0, 0, 255))));
            renderer->render(RenderQuad(texture, RectF(i * STRIPE, 0, (i + 1) * STRIPE, HEIGHT)));
            checked(renderer->flush());
        }
        select("shade");
        for (unsigned i = 2; i < 4; ++i) {
            checked(renderer->set_effect_parameter("amount", float((round + i) % 2)));
            renderer->render(RenderQuad(RectF(i * STRIPE, 0, (i + 1) * STRIPE, HEIGHT)));
            checked(renderer->flush());
        }
        auto image = pixels();
        for (unsigned i = 0; i < 4; ++i) {
            bool odd = (round + i) % 2;
            Pixel red{255, 0, 0, 255}, green{0, 255, 0, 255}, blue{0, 0, 255, 255};
            expect_pixel(image, WIDTH, i * STRIPE + STRIPE / 2, HEIGHT / 2,
                         i < 2 ? (odd ? green : red) : (odd ? red : blue));
        }
    }
}

TEST_F(VulkanRendererRegression, DeferredTextureUploadsOwnTheirPixelData) {
    for (auto format : {PixelFormat::RGBA32, PixelFormat::RGBA_F, PixelFormat::RGB24,
                        PixelFormat::BGR24, PixelFormat::BGRA32, PixelFormat::RGB_F}) {
        Image source(1, 1, format);
        auto bytes = source.span();
        if (format == PixelFormat::RGB_F || format == PixelFormat::RGBA_F) {
            constexpr std::array<float, 4> COLOR{1, 0, 0, 1};
            std::memcpy(bytes.data(), COLOR.data(), bytes.size());
        } else {
            std::ranges::fill(bytes, 0);
            bytes[format == PixelFormat::BGR24 || format == PixelFormat::BGRA32 ? 2 : 0] = 255;
            if (bytes.size() == 4)
                bytes[3] = 255;
        }
        auto texture = checked(renderer->create_texture(source));
        std::ranges::fill(bytes, 0);
        checked(renderer->start_frame());
        renderer->render(RenderQuad(texture, RectF(0, 0, WIDTH, HEIGHT)));
        expect_pixel(pixels(), WIDTH, WIDTH / 2, HEIGHT / 2, {255, 0, 0, 255});
    }
    auto empty = checked(renderer->create_texture(Image{}));
    checked(renderer->start_frame());
    renderer->render(render_flat_rect(RectF(0, 0, WIDTH, HEIGHT), {0, 255, 0, 255}));
    renderer->render(RenderQuad(empty, RectF(0, 0, WIDTH, HEIGHT)));
    expect_pixel(pixels(), WIDTH, WIDTH / 2, HEIGHT / 2, {0, 255, 0, 255});
}

TEST_F(VulkanRendererRegression, SpriteSubmissionOrderAndReuse) {
    constexpr std::array<Pixel, 8> COLORS{{
        {255, 0, 0, 255},
        {0, 255, 0, 255},
        {0, 0, 255, 255},
        {255, 255, 0, 255},
        {255, 0, 255, 255},
        {0, 255, 255, 255},
        {255, 128, 0, 255},
        {255, 255, 255, 255},
    }};
    constexpr Vec4B HALF{255, 255, 255, 128};
    renderer->set_multi_texturing_enabled(true);
    std::array<TexturePtr, COLORS.size()> textures;
    for (unsigned i = 0; i < COLORS.size(); ++i) {
        auto const& [r, g, b, a] = COLORS[i];
        textures[i] = checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(r, g, b, a))));
    }

    auto retained = checked(renderer->create_render_buffer());
    List<RenderPrimitive> sprites{RenderQuad(textures[0], RectF(0, 0, 24, 16), HALF)};
    checked(retained->set(sprites));
    auto other = checked(renderer->create_render_buffer());
    List<RenderPrimitive> replacement{RenderQuad(textures[1], RectF(24, 0, 48, 16))};
    checked(other->set(replacement));
    auto top = Mat3F::identity();
    top.translate(Vec2F(0, 48));
    auto middle = top;
    middle.translate(Vec2F(24, 0));
    auto right = middle;
    right.translate(Vec2F(24, 0));

    auto over = [](Pixel source, Pixel destination) {
        for (unsigned c = 0; c < 3; ++c)
            destination[c] = (128 * source[c] + 127 * destination[c] + 127) / 255;
        return destination;
    };

    using Clock = std::chrono::steady_clock;
    constexpr unsigned WARMUP = 2;
    unsigned const frames = std::getenv("ASTERBOUND_VK_STATS") ? WARMUP + 24 : 1;
    for (unsigned frame = 0; frame < frames; ++frame) {
        SCOPED_TRACE(frame);
        checked(renderer->start_frame());
        auto start = frame >= WARMUP ? Clock::now() : Clock::time_point{};
        for (unsigned row = 0; row < 8; ++row) {
            for (unsigned column = 0; column < 24; ++column) {
                unsigned x = column * 4, y = row * 6;
                renderer->render(RenderQuad(textures[(row + column) % textures.size()],
                                            RectF(x, y, x + 4, y + 6)));
            }
        }

        // The same red stripe goes below all eight verticals, then above them.
        // Grouping by texture across an intersection reverses one of the two.
        renderer->render(RenderQuad(textures[0], RectF(0, 12, WIDTH, 18), HALF));
        for (unsigned i = 0; i < textures.size(); ++i) {
            unsigned x = 12 * i + 4;
            renderer->render(RenderQuad(textures[i], RectF(x, 0, x + 4, 48), HALF));
        }
        renderer->render(RenderQuad(textures[0], RectF(0, 30, WIDTH, 36), HALF));
        renderer->render(RenderQuad(textures[2], RectF(0, 48, WIDTH, HEIGHT)));
        checked(renderer->flush());

        // Repeated translucent draws must accumulate even with identical bindings.
        for (unsigned i = 0; i < 3; ++i) {
            renderer->render(RenderQuad(textures[0], RectF(0, 0, 24, 16), HALF));
            checked(renderer->flush(top));
        }
        checked(renderer->render_buffer(retained, middle));
        checked(renderer->render_buffer(retained, middle));
        checked(renderer->render_buffer(retained, right));
        checked(renderer->render_buffer(other, right));
        checked(renderer->finish_frame());
        if (frame >= WARMUP) {
            auto elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start);
            std::fprintf(stderr, "sprite_us=%.3f\n", elapsed.count());
        }

        auto image = present_pixels();
        for (unsigned row = 0; row < 8; ++row) {
            for (unsigned column = 0; column < 24; ++column) {
                Pixel expected = COLORS[(row + column) % COLORS.size()];
                if (row == 2)
                    expected = over(COLORS[0], expected);
                if (column % 3 == 1)
                    expected = over(COLORS[column / 3], expected);
                if (row == 5)
                    expected = over(COLORS[0], expected);
                expect_pixel(image, WIDTH, column * 4 + 2, row * 6 + 3, expected, 2);
            }
        }
        expect_pixel(image, WIDTH, 12, 56, {224, 0, 31, 255});
        expect_pixel(image, WIDTH, 36, 56, {192, 0, 63, 255});
        expect_pixel(image, WIDTH, 60, 56, {128, 0, 127, 255});
        expect_pixel(image, WIDTH, 84, 56, COLORS[1]);
    }
}

TEST_F(VulkanRendererRegression, SpriteOrderAcrossShaderUniformScissorAndPrimitiveChanges) {
    renderer->set_multi_texturing_enabled(true);
    // The shader folds the right half onto the left. Disjoint input rectangles
    // are not evidence of independent fragments for an arbitrary mod effect.
    auto config = json(R"({"effectParameters":{
        "gain":{"uniform":"gain","type":"float","default":1.0}}})");
    checked(renderer->load_effect_config("fold", config,
                                         {{"vertex", R"(#version 450
layout(location=0) in vec2 vertexPosition;
layout(location=2) in vec4 vertexColor;
layout(location=0) out vec4 tint;
void main() {
    vec2 p = vertexPosition;
    if (p.x >= screenSize.x * 0.5) p.x -= screenSize.x * 0.5;
    gl_Position = vec4(p / screenSize * 2.0 - 1.0, 0, 1);
    tint = vertexColor;
}
)"},
                                          {"fragment", R"(#version 450
layout(location=0) in vec4 tint;
layout(location=0) out vec4 outColor;
void main() { outColor = vec4(tint.rgb * gain, tint.a); }
)"}}));
    constexpr Vec4B RED{255, 0, 0, 255}, GREEN{0, 255, 0, 255}, BLUE{0, 0, 255, 255};
    auto a = checked(renderer->create_texture(Image::filled({1, 1}, RED)));
    auto b = checked(renderer->create_texture(Image::filled({1, 1}, BLUE)));

    checked(renderer->start_frame());
    quad(WIDTH, HEIGHT, {16, 32, 64, 255});
    renderer->render(RenderQuad(a, RectF(0, 0, 48, 24)));
    renderer->render(RenderTriangle({0, 0}, {48, 0}, {0, 24}, GREEN));
    renderer->render(RenderQuad(a, RectF(12, 0, 24, 24)));
    checked(renderer->set_scissor_rect(RectI(6, 36, 42, 60)));
    select("fold");
    checked(renderer->set_effect_parameter("gain", 0.5f));
    renderer->render(RenderQuad(a, RectF(4, 32, 20, 44), RED));
    checked(renderer->set_effect_parameter("gain", 0.5f));
    renderer->render(RenderQuad(a, RectF(28, 32, 44, 44), GREEN));
    checked(renderer->set_effect_parameter("gain", 0.25f));
    renderer->render(RenderQuad(b, RectF(60, 32, 84, 44), BLUE));
    checked(renderer->set_effect_parameter("gain", 1.0f));
    renderer->render(RenderQuad(a, RectF(4, 48, 20, 64), RED));
    renderer->render(RenderQuad(b, RectF(60, 48, 84, 64), BLUE));
    renderer->render(RenderQuad(a, RectF(28, 48, 44, 64), RED));
    checked(renderer->set_scissor_rect({}));
    renderer->render(RenderQuad(a, RectF(4, 24, 44, 28), GREEN));

    auto image = pixels();
    expect_pixel(image, WIDTH, 4, 4, {0, 255, 0, 255});
    expect_pixel(image, WIDTH, 16, 4, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, 36, 20, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, 4, 26, {0, 255, 0, 255});
    expect_pixel(image, WIDTH, 8, 40, {128, 0, 0, 255});
    expect_pixel(image, WIDTH, 16, 40, {0, 0, 64, 255});
    expect_pixel(image, WIDTH, 32, 40, {0, 0, 64, 255});
    expect_pixel(image, WIDTH, 40, 40, {0, 128, 0, 255});
    expect_pixel(image, WIDTH, 16, 52, {0, 0, 255, 255});
    expect_pixel(image, WIDTH, 32, 52, {255, 0, 0, 255});
    for (auto [x, y] : std::array{std::pair{5u, 40u}, std::pair{42u, 40u}, std::pair{16u, 35u},
                                  std::pair{32u, 60u}, std::pair{72u, 52u}})
        expect_pixel(image, WIDTH, x, y, {16, 32, 64, 255});
}

TEST_F(VulkanRendererRegression, VertexTextureSlotsKeepWhiteFallbackAndDistinctPixels) {
    constexpr Pixel WHITE{255, 255, 255, 255};
    constexpr std::array<Pixel, 4> COLORS{{
        {255, 0, 0, 255},
        {0, 255, 0, 255},
        {0, 0, 255, 255},
        {255, 255, 0, 255},
    }};
    constexpr unsigned STRIPE = WIDTH / COLORS.size();
    renderer->set_multi_texturing_enabled(true);
    effect("slots", json("{}"), R"(
        int slot = int(uv.x * 4.0);
        vec2 point = vec2(0.5);
        outColor = slot == 0 ? texture(texture0, point)
                 : slot == 1 ? texture(texture1, point)
                 : slot == 2 ? texture(texture2, point)
                             : texture(texture3, point);
    )");
    std::array<TexturePtr, COLORS.size()> textures;
    for (unsigned slot = 0; slot < COLORS.size(); ++slot) {
        auto const& [r, g, b, a] = COLORS[slot];
        textures[slot] =
            checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(r, g, b, a))));
    }

    checked(renderer->start_frame());
    select("slots");
    quad(WIDTH, HEIGHT / 4);
    checked(renderer->flush());
    renderer->render(RenderQuad(textures[0], RectF(0, HEIGHT / 4, WIDTH, HEIGHT / 2)));
    checked(renderer->flush());
    for (unsigned slot = 0; slot < COLORS.size(); ++slot)
        renderer->render(RenderQuad(textures[slot],
                                    RectF(slot * STRIPE, HEIGHT / 2, (slot + 1) * STRIPE, HEIGHT)));

    auto image = pixels();
    for (unsigned slot = 0; slot < COLORS.size(); ++slot) {
        auto x = slot * STRIPE + STRIPE / 2;
        expect_pixel(image, WIDTH, x, HEIGHT / 8, WHITE);
        expect_pixel(image, WIDTH, x, 3 * HEIGHT / 8, slot == 0 ? COLORS[0] : WHITE);
        expect_pixel(image, WIDTH, x, 3 * HEIGHT / 4, COLORS[slot]);
    }
}

TEST_F(VulkanRendererRegression, AtlasAcceptsNewPixelsBetweenBatchesInOneFrame) {
    auto group =
        checked(renderer->create_texture_group(TextureGroupSize::Small, TextureFiltering::Nearest));
    auto first = checked(group->create(Image::filled({8, 8}, Vec4B(255, 0, 0, 255))));
    checked(renderer->start_frame());
    renderer->render(RenderQuad(first, RectF(0, 0, WIDTH / 2, HEIGHT)));
    checked(renderer->flush());

    // This queues another patch on the same atlas page after the first draw.
    auto second = checked(group->create(Image::filled({8, 8}, Vec4B(0, 255, 0, 255))));
    renderer->render(RenderQuad(second, RectF(WIDTH / 2, 0, WIDTH, HEIGHT)));
    auto image = pixels();
    expect_pixel(image, WIDTH, WIDTH / 4, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, 3 * WIDTH / 4, HEIGHT / 2, {0, 255, 0, 255});
}

TEST_F(VulkanRendererRegression, ThreadedEffectTextureRejectsMalformedViewsInOrder) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "upload", json(R"({
        "effectTextures":{"map":{"textureUniform":"sampleMap"}},
        "effectParameters":{"mode":{"type":"int","uniform":"probeMode","default":1}}
    })"),
           R"(
        vec4 sampleValue = texelFetch(sampleMap, ivec2(0), 0);
        outColor = vec4(sampleValue.rgb + (1.0 - sampleValue.a) * vec3(1, 0, 1), 1);
    )");
    constexpr unsigned STRIPE = WIDTH / 4;
    auto draw = [&](unsigned stripe) {
        threaded.render(RenderQuad(RectF(stripe * STRIPE, 0, (stripe + 1) * STRIPE, HEIGHT),
                                   Vec4B::filled(255)));
    };
    auto red = Image::filled({1, 1}, {255, 0, 0, 255});
    auto green = Image::filled({1, 1}, {0, 255, 0, 255});
    checked(threaded.start_frame());
    ASSERT_TRUE(checked(threaded.switch_effect_config("upload")));
    checked(threaded.set_effect_texture("map", red));
    draw(0);

    constexpr std::array<std::uint8_t, 5> BROKEN{0, 0, 255, 255, 0};
    ImageView invalid(red);
    invalid.data = BROKEN;
    auto oversized = threaded.set_effect_texture("map", invalid);
    ASSERT_FALSE(oversized);
    EXPECT_NE(oversized.error().what().find("byte count"), std::string::npos);
    invalid.data = std::span(BROKEN).first(3);
    EXPECT_FALSE(threaded.set_effect_texture("map", invalid));
    invalid.size = {0, 1};
    EXPECT_FALSE(threaded.set_effect_texture("map", invalid));
    invalid.data = {};
    constexpr unsigned MAX = std::numeric_limits<unsigned>::max();
    invalid.size = {MAX, MAX};
    auto overflow = threaded.set_effect_texture("map", invalid);
    ASSERT_FALSE(overflow);
    EXPECT_NE(overflow.error().what().find("addressable storage"), std::string::npos);
    draw(1);

    checked(threaded.set_effect_texture("map", green));
    draw(2);
    ImageView empty;
    empty.size = {0, 3};
    checked(threaded.set_effect_texture("map", empty));
    draw(3);
    checked(threaded.finish_frame());
    auto ticket = threaded.frame_ticket();
    checked(threaded.consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded.retire(ticket));
    expect_pixel(frame, WIDTH, STRIPE / 2, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 3 * STRIPE / 2, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 5 * STRIPE / 2, HEIGHT / 2, {0, 255, 0, 255});
    expect_pixel(frame, WIDTH, 7 * STRIPE / 2, HEIGHT / 2, {255, 0, 255, 255});

    ASSERT_TRUE(checked(threaded.switch_effect_config("upload")));
    checked(threaded.set_effect_parameter("mode", 1.5f));
    auto failure = threaded.drain();
    ASSERT_FALSE(failure);
    ASSERT_NE(failure.error().what().find("parameter type mismatch"), std::string::npos);
    auto rejectedAfterFailure = threaded.set_effect_texture("map", invalid);
    ASSERT_FALSE(rejectedAfterFailure);
    EXPECT_EQ(rejectedAfterFailure.error().what(), failure.error().what());

    ThreadedRenderer released(renderer, dispatcher);
    checked(released.release_resources());
    auto rejectedAfterRelease = released.set_effect_texture("map", invalid);
    ASSERT_FALSE(rejectedAfterRelease);
    EXPECT_NE(rejectedAfterRelease.error().what().find("released"), std::string::npos);
}

TEST_F(VulkanRendererRegression, ThreadedEffectTextureSnapshotsSlotLayoutChanges) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "upload", json(R"({"effectTextures":{"map":{"textureUniform":"sampleMap"}}})"),
           R"(
        ivec2 point = ivec2(textureSize(sampleMap, 0).x - 1, 0);
        outColor = texelFetch(sampleMap, point, 0);
    )");
    auto verifyUpload = [&](Image source, Pixel expected) {
        checked(threaded.start_frame());
        ASSERT_TRUE(checked(threaded.switch_effect_config("upload")));
        checked(threaded.set_effect_texture("map", source));
        threaded.render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
        checked(threaded.finish_frame());
        // Reuse and then free the producer's memory before main replays the command.
        std::ranges::fill(source.span(), 0);
        source = Image();
        auto ticket = threaded.frame_ticket();
        checked(threaded.consume_frame(ticket));
        auto frame = present_pixels();
        checked(threaded.retire(ticket));
        expect_pixel(frame, WIDTH, WIDTH / 2, HEIGHT / 2, expected);
    };
    auto wide = Image::filled({2, 1}, {255, 0, 0, 255});
    wide.set32(1, 0, {0, 255, 0, 255});
    verifyUpload(Image::filled({1, 1}, {255, 0, 0, 255}), {255, 0, 0, 255});
    verifyUpload(std::move(wide), {0, 255, 0, 255});
    verifyUpload(Image::filled({1, 1}, {0, 0, 255, 255}), {0, 0, 255, 255});
    verifyUpload(Image::filled({1, 1}, {255, 255, 0, 255}), {255, 255, 0, 255});
    verifyUpload(float_image({1, 1}, std::array<RgbF, 1>{RgbF{0, 1, 1}}), {0, 255, 255, 255});
    verifyUpload(Image::filled({1, 1}, {255, 0, 0, 255}, PixelFormat::BGRA32), {0, 0, 255, 255});
}

TEST_F(VulkanRendererRegression, ThreadedSharedTextureSnapshotsOneUploadForTwoEffects) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    checked(threaded.load_config(json(R"({"textures":{"mod.mask":{
        "textureAddressing":"wrap","scriptable":true}}})")));
    EXPECT_TRUE(threaded.shared_texture_scriptable("mod.mask"));
    EXPECT_FALSE(threaded.shared_texture_scriptable("lightMap"));
    effect(threaded, "first", json(R"({"effectTextures":{"mod.mask":{
        "textureUniform":"maskA","textureSizeUniform":"sizeA"}}})"),
           "outColor = sizeA.x == 2 ? texture(maskA, vec2(1.25, 0.5)) : vec4(0);");
    effect(threaded, "second", json(R"({"effectTextures":{"mod.mask":{
        "textureUniform":"maskB","textureSizeUniform":"sizeB"}}})"),
           "outColor = texelFetch(maskB, ivec2(sizeB) - 1, 0);");

    auto& copies = vk.lightMapUploads.emplace();
    checked(threaded.start_frame());
    auto source = Image::filled({2, 1}, {255, 0, 0, 255});
    source.set32(1, 0, {0, 255, 0, 255});
    checked(threaded.set_shared_texture("mod.mask", source));
    source = Image();
    auto stripe = [&](unsigned i) {
        threaded.render(
            RenderQuad(RectF(i * WIDTH / 3, 0, (i + 1) * WIDTH / 3, HEIGHT), Vec4B::filled(255)));
    };
    ASSERT_TRUE(checked(threaded.switch_effect_config("first")));
    stripe(0);
    ASSERT_TRUE(checked(threaded.switch_effect_config("second")));
    stripe(1);
    auto blue = float_image({1, 2}, std::array<RgbF, 2>{{{1, 1, 1}, {0, 0, 1}}});
    ImageView invalid(blue);
    invalid.data = invalid.data.first(1);
    EXPECT_FALSE(threaded.set_shared_texture("mod.mask", invalid));
    EXPECT_FALSE(threaded.set_shared_texture("mod.Mask", blue));
    checked(threaded.set_shared_texture("mod.mask", blue));
    stripe(2);
    checked(threaded.finish_frame());
    auto ticket = threaded.frame_ticket();
    checked(threaded.consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded.retire(ticket));
    expect_pixel(frame, WIDTH, WIDTH / 6, 4, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, WIDTH / 2, 4, {0, 255, 0, 255});
    expect_pixel(frame, WIDTH, 5 * WIDTH / 6, 4, {0, 0, 255, 255});
    EXPECT_EQ(std::ranges::count_if(copies,
                                    [](auto const& copy) {
                                        return copy.region.imageExtent.width == 2 &&
                                               copy.region.imageExtent.height == 1;
                                    }),
              1);
    EXPECT_EQ(std::ranges::count_if(copies,
                                    [](auto const& copy) {
                                        return copy.region.imageExtent.width == 1 &&
                                               copy.region.imageExtent.height == 2;
                                    }),
              1);
}

TEST_F(VulkanRendererRegression, SharedTextureLazyInitializationReloadAndRemoval) {
    auto ledger = std::make_shared<ResourceLedger>();
    checked(renderer->set_resource_budget(ResourceBudget{}, ledger));
    auto config = json(R"({"textures":{
        "unused":{"initialSize":[1024,1024]},"mask":{"initialSize":[3,2],"scriptable":true}}})");
    auto install = [&](Json const& settings) {
        checked(renderer->load_config(settings));
        effect("probe", json(R"({"effectTextures":{"mask":{
            "textureUniform":"maskImage","textureSizeUniform":"maskSize"}}})"),
               "vec4 s = texelFetch(maskImage, ivec2(0), 0);"
               "outColor = vec4(s.r, s.a, maskSize.x / 3.0, 1);");
    };
    auto draw = [&](Pixel expected) {
        checked(renderer->start_frame());
        select("probe");
        quad(WIDTH, HEIGHT);
        expect_pixel(pixels(), WIDTH, 8, 8, expected);
    };
    install(config);
    EXPECT_EQ(ledger->usage().textureBytes, 0u);
    draw({0, 0, 255, 255});
    EXPECT_EQ(ledger->usage().textureBytes, 3 * 2 * 4u);
    auto red = Image::filled({1, 1}, {255, 0, 0, 255});
    checked(renderer->set_shared_texture("mask", red));
    for (auto invalid :
         {R"({"":{"initialSize":[1,1]}})", R"({"bad key":{}})", R"({"bad":{"initialSize":[0,2]}})",
          R"({"bad":{"initialSize":[-1,2]}})", R"({"bad":{"initialSize":[1.5,2]}})",
          R"({"bad":{"initialSize":[1]}})", R"({"bad":{"initialSize":[4294967296,1]}})",
          R"({"bad":{"textureFiltering":"bad"}})", R"({"liquidMap":{}})",
          R"({"lightMap":{"scriptable":true}})"}) {
        SCOPED_TRACE(invalid);
        EXPECT_FALSE(renderer->load_config(checked(config.set("textures", json(invalid)))));
    }
    draw({255, 255, 85, 255});
    auto retained = checked(config.set("retainScriptableValues", true));
    install(retained);
    draw({255, 255, 85, 255});
    install(checked(retained.set_path("textures.mask.scriptable", false)));
    EXPECT_FALSE(renderer->shared_texture_scriptable("mask"));
    draw({0, 0, 255, 255});
    checked(renderer->set_shared_texture("mask", red));
    install(config);
    draw({0, 0, 255, 255});
    checked(renderer->load_config(json("{}")));
    EXPECT_FALSE(renderer->shared_texture_scriptable("mask"));
    EXPECT_FALSE(renderer->set_shared_texture("mask", red));
    for (int i = 0; i < 2; ++i) {
        checked(renderer->start_frame());
        pixels();
    }
    EXPECT_EQ(ledger->usage().textureBytes, 0u);
}

TEST_F(VulkanRendererRegression, SharedTextureRotationHonorsFencesAndBudget) {
    auto ledger = std::make_shared<ResourceLedger>();
    ResourceBudget budget;
    checked(renderer->set_resource_budget(budget, ledger));
    checked(renderer->load_config(json(R"({"textures":{"mask":{}}})")));
    for (auto name : {"a", "b"})
        effect(name, json(R"({"effectTextures":{"mask":{"textureUniform":"maskImage"}}})"),
               "outColor = texture(maskImage, uv);");
    auto& copies = vk.lightMapUploads.emplace();
    auto draw = [&](unsigned char red) {
        checked(renderer->start_frame());
        copies.clear();
        checked(renderer->set_shared_texture("mask", Image::filled({8, 4}, {red, 0, 0, 255})));
        select("a");
        quad(WIDTH / 2, HEIGHT);
        select("b");
        renderer->render(RenderQuad(RectF(WIDTH / 2, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
        auto image = pixels();
        expect_pixel(image, WIDTH, 4, 4, {red, 0, 0, 255});
        expect_pixel(image, WIDTH, WIDTH - 4, 4, {red, 0, 0, 255});
        auto count = std::ranges::count_if(copies, [](auto const& copy) {
            return copy.region.imageExtent.width == 8 && copy.region.imageExtent.height == 4;
        });
        EXPECT_EQ(count, 1);
        return copies.empty() ? VkImage{} : copies.front().image;
    };
    constexpr unsigned BYTES = 8 * 4 * 4;
    auto first = draw(31);
    EXPECT_EQ(ledger->usage().textureBytes, BYTES);
    auto second = draw(63);
    EXPECT_NE(first, second);
    EXPECT_EQ(draw(95), first);
    EXPECT_EQ(draw(127), second);
    EXPECT_EQ(ledger->usage().textureBytes, 2 * BYTES);
    budget.textureBytes = BYTES;
    checked(renderer->set_resource_budget(budget, ledger));
    checked(renderer->start_frame());
    select("a");
    quad(WIDTH, HEIGHT);
    expect_pixel(pixels(), WIDTH, 4, 4, {127, 0, 0, 255});
    EXPECT_EQ(ledger->usage().textureBytes, BYTES);
}

TEST_F(VulkanRendererRegression, EffectTextureReplacementPreservesTheEarlierBatch) {
    effect("replacement", json(R"({"effectTextures":{"map":{"textureUniform":"sampleMap"}}})"),
           "outColor = texture(sampleMap, uv);");
    auto first = Image::filled({1, 1}, Vec4B(255, 0, 0, 255));
    auto second = Image::filled({1, 1}, Vec4B(0, 0, 255, 255));
    checked(renderer->start_frame());
    select("replacement");
    checked(renderer->set_effect_texture("map", ImageView(first)));
    renderer->render(RenderQuad(RectF(0, 0, WIDTH / 2, HEIGHT), Vec4B::filled(255)));
    checked(renderer->set_effect_texture("map", ImageView(second)));
    renderer->render(RenderQuad(RectF(WIDTH / 2, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
    auto image = pixels();
    expect_pixel(image, WIDTH, WIDTH / 4, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, 3 * WIDTH / 4, HEIGHT / 2, {0, 0, 255, 255});
}

TEST_F(VulkanRendererRegression, LightMapUploadsTrackPhysicalImageHistory) {
    effect("lighting", json(R"({"effectTextures":{"lightMap":{"textureUniform":"map"}}})"),
           "outColor = texture(map, uv);");
    constexpr unsigned W = 12, H = 8;
    constexpr RgbF RED{1, 0, 0}, GREEN{0, 1, 0}, BLUE{0, 0, 1};
    std::array<RgbF, W * H> texels;
    texels.fill(RED);
    texels[0] = BLUE;
    texels[W * H - 1] = GREEN;
    auto& copies = vk.lightMapUploads.emplace();
    std::size_t uploaded = 0, full = 0;
    auto draw = [&](unsigned x, unsigned y, unsigned w, unsigned h) {
        SCOPED_TRACE(testing::Message() << x << ',' << y << " + " << w << 'x' << h);
        checked(renderer->start_frame());
        select("lighting");
        copies.clear();
        checked(renderer->set_effect_texture("lightMap", float_image({W, H}, texels)));
        EXPECT_EQ(copies.size(), w ? 1u : 0u);
        VkImage target = VK_NULL_HANDLE;
        if (!copies.empty()) {
            target = copies.front().image;
            auto const& region = copies.front().region;
            EXPECT_EQ(region.imageOffset.x, static_cast<int>(x));
            EXPECT_EQ(region.imageOffset.y, static_cast<int>(y));
            EXPECT_EQ(region.imageExtent.width, w);
            EXPECT_EQ(region.imageExtent.height, h);
            uploaded += region.imageExtent.width * region.imageExtent.height * sizeof(RgbaF);
        }
        full += W * H * sizeof(RgbaF);
        quad(WIDTH, HEIGHT);
        auto frame = pixels();
        for (unsigned row = 0; row < H; ++row)
            for (unsigned col = 0; col < W; ++col) {
                auto const& rgb = texels[row * W + col];
                expect_pixel(frame, WIDTH, col * 8 + 4, row * 8 + 4,
                             {quantize_byte(rgb[0]), quantize_byte(rgb[1]), quantize_byte(rgb[2]),
                              255});
            }
        return target;
    };

    auto first = draw(0, 0, W, H);
    texels[2 * W + 6] = GREEN;
    auto second = draw(0, 0, W, H);
    EXPECT_NE(first, second);
    texels[4 * W + 4] = BLUE;
    texels[3 * W + 5] = GREEN;
    // The first image also needs the previous frame's edit at (6, 2).
    EXPECT_EQ(draw(4, 2, 3, 3), first);
    texels[4 * W + 4] = texels[3 * W + 5] = texels[2 * W + 6] = RED;
    EXPECT_EQ(draw(6, 2, 1, 1), second);
    draw(0, 0, 0, 0);  // Identical to the pinned binding.
    texels[2 * W + 6] = texels[3 * W + 5] = GREEN;
    texels[4 * W + 4] = BLUE;
    draw(0, 0, 0, 0);  // Identical only to the recycled first image.
    texels[4 * W + 4] = texels[3 * W + 5] = texels[2 * W + 6] = RED;
    texels[W * (H - 1)] = texels[W * H - 1] = BLUE;
    EXPECT_EQ(draw(0, H - 1, W, 1), second);
    if (std::getenv("ASTERBOUND_VK_STATS"))
        std::fprintf(stderr, "lightmap_upload_bytes=%zu full_bytes=%zu\n", uploaded, full);
}

TEST_F(VulkanRendererRegression, LightMapReplacementRetriesAndHonorsBudgets) {
    effect("lighting", json(R"({
        "effectTextures":{"lightMap":{"textureUniform":"map","textureAddressing":"wrap"}}
    })"),
           "outColor = texture(map, uv);");
    ResourceBudget budget;
    auto ledger = std::make_shared<ResourceLedger>();
    checked(renderer->set_resource_budget(budget, ledger));
    auto red = float_image({2, 1}, std::array<RgbF, 2>{{{1, 0, 0}, {1, 0, 0}}});
    auto blue = float_image({2, 1}, std::array<RgbF, 2>{{{0, 0, 1}, {0, 0, 1}}});
    checked(renderer->start_frame());
    select("lighting");
    vk.failNextSampler = true;
    EXPECT_FALSE(renderer->set_effect_texture("lightMap", red));
    EXPECT_EQ(vk.failedSamplers, 1u);
    EXPECT_EQ(ledger->usage().imageBytes, 0u);
    checked(renderer->set_effect_texture("lightMap", red));
    ImageView invalid(blue);
    invalid.data = invalid.data.first(invalid.data.size() - 1);
    EXPECT_FALSE(renderer->set_effect_texture("lightMap", invalid));
    quad(WIDTH / 2, HEIGHT);
    checked(renderer->set_effect_texture("lightMap", blue));
    renderer->render(RenderQuad(RectF(WIDTH / 2, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
    auto frame = pixels();
    expect_pixel(frame, WIDTH, WIDTH / 4, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 3 * WIDTH / 4, HEIGHT / 2, {0, 0, 255, 255});
    EXPECT_EQ(ledger->usage().imageBytes, red.size_bytes() + blue.size_bytes());

    auto replacement = std::make_shared<ResourceLedger>();
    budget.imageBytes = 0;
    checked(renderer->set_resource_budget(budget, replacement));
    EXPECT_EQ(ledger->usage().imageBytes, 0u);
    checked(renderer->start_frame());
    select("lighting");
    auto& copies = vk.lightMapUploads.emplace();
    checked(renderer->set_effect_texture("lightMap", blue));
    ASSERT_EQ(copies.size(), 1u);
    EXPECT_EQ(copies.front().region.imageExtent.width, 2u);
    EXPECT_EQ(replacement->usage().imageBytes, 0u);
    quad(WIDTH, HEIGHT);
    expect_pixel(pixels(), WIDTH, 4, 4, {0, 0, 255, 255});
}

TEST_F(VulkanRendererRegression, LightMapPendingAndRgbaWritesInvalidateTheSameImage) {
    effect("lighting", json(R"({"effectTextures":{"lightMap":{"textureUniform":"map"}}})"),
           "vec4 v = texture(map, uv); outColor = vec4(v.r, v.g, 1.0 - v.a, 1);");
    auto red = float_image({1, 1}, std::array<RgbF, 1>{RgbF{1, 0, 0}});
    auto green = float_image({1, 1}, std::array<RgbF, 1>{RgbF{0, 1, 0}});
    auto transparent = float_image({1, 1}, std::array<RgbaF, 1>{RgbaF{0, 0, 0, 0}});
    auto show = [&](Image const& image, Pixel color) {
        checked(renderer->start_frame());
        select("lighting");
        checked(renderer->set_effect_texture("lightMap", image));
        quad(WIDTH, HEIGHT);
        expect_pixel(pixels(), WIDTH, 4, 4, color);
        // Leave the effect unbound on the other slot so the next setter can reuse the image.
        checked(renderer->start_frame());
        pixels();
    };
    show(red, {255, 0, 0, 255});
    checked(renderer->set_screen_size({0, 0}));
    checked(renderer->start_frame());
    select("lighting");
    checked(renderer->set_effect_texture("lightMap", green));
    checked(renderer->finish_frame());
    ImDrawData empty;
    EXPECT_FALSE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(renderer->set_screen_size({WIDTH, HEIGHT}));
    // An old red shadow must not skip replacing the queued green upload.
    show(red, {255, 0, 0, 255});
    show(transparent, {0, 0, 255, 255});
    show(red, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, LightMapSkippedFramesOwnAndReplacePendingPixels) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "lighting",
           json(R"({"effectTextures":{"lightMap":{"textureUniform":"map"}}})"),
           "outColor = texture(map, uv);");
    auto begin = [&] {
        checked(threaded.start_frame());
        EXPECT_TRUE(checked(threaded.switch_effect_config("lighting")));
    };
    auto consume = [&] {
        checked(threaded.finish_frame());
        auto ticket = threaded.frame_ticket();
        checked(threaded.consume_frame(ticket));
        return ticket;
    };
    auto show = [&](Pixel bottom, Pixel top) {
        threaded.render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
        auto ticket = consume();
        auto frame = present_pixels();
        checked(threaded.retire(ticket));
        expect_pixel(frame, WIDTH, WIDTH / 2, HEIGHT / 4, bottom);
        expect_pixel(frame, WIDTH, WIDTH / 2, 3 * HEIGHT / 4, top);
    };
    auto red = float_image({2, 1}, std::array<RgbF, 2>{{{1, 0, 0}, {1, 0, 0}}});
    begin();
    checked(threaded.set_effect_texture("lightMap", red));
    show({255, 0, 0, 255}, {255, 0, 0, 255});

    checked(threaded.set_screen_size({0, 0}));
    begin();
    ImageView tall(red);
    tall.size = {1, 2};
    checked(threaded.set_effect_texture("lightMap", tall));
    checked(threaded.set_effect_texture("lightMap",
                                        float_image({1, 2},
                                                    std::array<RgbF, 2>{{{0, 1, 0}, {0, 0, 1}}})));
    auto ticket = consume();
    ImDrawData empty;
    EXPECT_FALSE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(threaded.retire(ticket));

    checked(threaded.set_screen_size({WIDTH, HEIGHT}));
    begin();
    // No new upload command: the last skipped replacement must survive slot reuse.
    show({0, 255, 0, 255}, {0, 0, 255, 255});
    checked(threaded.release_resources());
}

TEST_F(VulkanRendererRegression, PrimitiveCornersKeepPixelUvsVertexColorsAndBlendOrder) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("interface", bundled_effect_config("interface"));

    constexpr std::array<Vec4B, 6> TEXELS{{
        {255, 0, 0, 255},
        {0, 255, 0, 255},
        {0, 0, 255, 255},
        {0, 255, 255, 255},
        {255, 0, 255, 255},
        {255, 255, 0, 255},
    }};
    Image image(3, 2);
    for (unsigned y = 0; y < 2; ++y)
        for (unsigned x = 0; x < 3; ++x)
            image.set32(x, y, TEXELS[y * 3 + x]);
    auto texture = checked(renderer->create_texture(image));
    constexpr Vec4B TINT{128, 192, 255, 255};
    constexpr Vec4B BACKGROUND{16, 32, 64, 255};

    checked(renderer->start_frame());
    select("interface");
    renderer->render(render_flat_rect(RectF(0, 0, WIDTH, HEIGHT), BACKGROUND));
    renderer->render(RenderQuad(texture, Vec2F(4, 6), 8.0f, TINT));
    renderer->render(RenderQuad(texture, Vec2F(30, 58), -8.0f, TINT));
    renderer->render(RenderQuad(texture, RectF(34, 8, 70, 28), TINT));
    // Crop the right two columns and mirror them horizontally.
    renderer->render(RenderQuad(std::move(texture), {40, 40}, {3, 0}, {64, 40}, {1, 0}, {64, 56},
                                {1, 2}, {40, 56}, {3, 2}, TINT));
    constexpr Vec4B RED{255, 0, 0, 128}, GREEN{0, 255, 0, 128};
    renderer->render(RenderQuad({}, RenderVertex{{58, 14}, {}, RED, 0.0f},
                                RenderVertex{{82, 14}, {}, GREEN, 0.0f},
                                RenderVertex{{82, 24}, {}, GREEN, 0.0f},
                                RenderVertex{{58, 24}, {}, RED, 0.0f}));
    renderer->render(RenderTriangle({82, 40}, {94, 40}, {82, 56}, {61, 97, 149, 255}));

    auto frame = pixels();
    auto texel = [&](unsigned x, unsigned y) -> Pixel {
        auto color = TEXELS[y * 3 + x];
        constexpr std::uint8_t ZERO = 0;
        return {color[0] ? TINT[0] : ZERO, color[1] ? TINT[1] : ZERO, color[2] ? TINT[2] : ZERO,
                255};
    };
    for (unsigned y = 0; y < 2; ++y) {
        for (unsigned x = 0; x < 3; ++x) {
            expect_pixel(frame, WIDTH, 8 + x * 8, 10 + y * 8, texel(x, y));
            expect_pixel(frame, WIDTH, 25 - x * 8, 53 - y * 8, texel(x, y));
            expect_pixel(frame, WIDTH, 40 + x * 12, 10 + y * 16, texel(x, y));
        }
        expect_pixel(frame, WIDTH, 46, 44 + y * 8, texel(2, y));
        expect_pixel(frame, WIDTH, 58, 44 + y * 8, texel(1, y));
    }
    constexpr Pixel BACKGROUND_PIXEL{BACKGROUND[0], BACKGROUND[1], BACKGROUND[2], BACKGROUND[3]};
    for (auto [x, y] : std::array{std::pair{3u, 10u}, std::pair{28u, 10u}, std::pair{30u, 50u},
                                  std::pair{70u, 10u}, std::pair{64u, 44u}, std::pair{92u, 54u}})
        expect_pixel(frame, WIDTH, x, y, BACKGROUND_PIXEL);
    expect_pixel(frame, WIDTH, 84, 42, {61, 97, 149, 255});

    // Compare interpolation and source-over independently both on the blue
    // bottom-right texel and over background beyond the textured rectangle.
    auto blended = [](unsigned x, Pixel dst) -> Pixel {
        double fraction = (x + 0.5 - 58) / 24;
        constexpr double ALPHA = 128.0 / 255.0;
        return {quantize_byte((1 - fraction) * ALPHA + dst[0] / 255.0 * (1 - ALPHA)),
                quantize_byte(fraction * ALPHA + dst[1] / 255.0 * (1 - ALPHA)),
                quantize_byte(dst[2] / 255.0 * (1 - ALPHA)), 255};
    };
    expect_pixel(frame, WIDTH, 65, 16, blended(65, texel(2, 0)));
    expect_pixel(frame, WIDTH, 76, 16, blended(76, BACKGROUND_PIXEL));
}

TEST_F(VulkanRendererRegression, DeferredClearSurvivesHistoryAndClippedCopies) {
    checked(renderer->load_config(json(R"({"frameBuffers":{
        "source":{}, "history":{"clear":false}}})")));
    solid("paint", R"({"frameBuffer":"history"})");
    solid("reset", R"({"frameBuffer":"history","blitFrameBuffer":"source"})");
    solid("show", R"({"blitFrameBuffer":"history"})");
    solid("window", "{}");
    constexpr Pixel RED{255, 0, 0, 255}, BLACK{0, 0, 0, 255};

    checked(renderer->start_frame());
    select("paint");
    quad(WIDTH, HEIGHT, RED);
    select("show");
    expect_pixel(pixels(), WIDTH, 16, 12, RED);

    checked(renderer->start_frame());
    select("window");
    quad(WIDTH, HEIGHT, RED);
    select("reset");
    expect_pixel(pixels(), WIDTH, 16, 12, RED);

    checked(renderer->start_frame());
    select("window");
    quad(WIDTH, HEIGHT, RED);
    checked(renderer->set_scissor_rect(RectI(0, 0, WIDTH / 2, HEIGHT)));
    select("show");
    checked(renderer->set_scissor_rect({}));
    auto image = pixels();
    expect_pixel(image, WIDTH, 16, 12, BLACK);
    expect_pixel(image, WIDTH, 74, 12, RED);

    checked(renderer->start_frame());
    expect_pixel(pixels(), WIDTH, 74, 12, BLACK);
}

TEST_F(VulkanRendererRegression, RepeatedPingPongPassesSamplePreviousResult) {
    repeated_passes();
}

TEST_F(VulkanRendererRegression, TransientPassesReleaseSkippedInputsAndRetainSignedValues) {
    auto ledger = std::make_shared<ResourceLedger>();
    checked(renderer->set_resource_budget(ResourceBudget{}, ledger));
    auto samplers = vk.createdSamplers;
    checked(renderer->load_config(json(R"({"frameBuffers":{"scratch":{
        "sizeDiv":2, "transient":true, "singleChannel":true, "clear":false,
        "textureFiltering":"linear", "textureAddressing":"wrap"
    }}})")));
    effect("produce", json(R"({"frameBuffer":"scratch","fullOverwrite":true,
                                "includeVBTextures":false,"postProcess":true})"),
           "outColor = vec4(-2, 0, 0, 0);");
    auto read = json(R"({"includeVBTextures":false,"postProcess":true,
        "frameBufferTextures":[{"framebuffer":"scratch","texture":"input"}],
        "effectTextures":{"input":{"textureUniform":"source","textureSizeUniform":"extent"}}})");
    effect("consumer", read, "outColor = vec4(extent / 128.0, -texture(source, uv).r / 4.0, 1);");
    effect("onlyWhenActive", read, "outColor = vec4(texture(source, uv).rrr, 1);");
    auto draw = [&](bool enabled) {
        checked(renderer->start_frame());
        select("produce");
        if (enabled) {
            quad(WIDTH / 2, HEIGHT / 2);
            select("onlyWhenActive");
            quad(WIDTH, HEIGHT);
        }
        select("consumer");
        quad(WIDTH, HEIGHT);
        return pixels();
    };
    constexpr Pixel EMPTY{2, 2, 0, 255}, PRODUCED{96, 64, 128, 255};
    expect_pixel(draw(false), WIDTH, 30, 35, EMPTY);
    EXPECT_EQ(vk.createdSamplers, samplers);
    expect_pixel(draw(true), WIDTH, 30, 35, PRODUCED);
    auto retired = ledger->usage().retired;
    expect_pixel(draw(false), WIDTH, 30, 35, EMPTY);
    // Recycle the producing frame slot. Even the omitted consumer must
    // release its image reference, without pooling this transient allocation.
    expect_pixel(draw(false), WIDTH, 30, 35, EMPTY);
    EXPECT_GT(ledger->usage().retired, retired);
    expect_pixel(draw(true), WIDTH, 30, 35, PRODUCED);
}

TEST_F(VulkanRendererRegression, OverwriteRequiresFullCoverageAndKeepsPersistentHistory) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"history":{
        "size":[1,1], "singleChannel":true, "clear":false, "double":true
    }}})")));
    effect("advance", json(R"({"frameBuffer":"history","fullOverwrite":true,"postProcess":true,
        "frameBufferTextures":[{"framebuffer":"history","texture":"previous"}],
        "effectTextures":{"previous":{"textureUniform":"previous"}}})"),
           "outColor = vec4(texelFetch(previous, ivec2(0), 0).r + 0.25, 0, 0, 0);");
    effect("display", json(R"({"fullOverwrite":true,"postProcess":true,
        "frameBufferTextures":[{"framebuffer":"history","texture":"input"}],
        "effectTextures":{"input":{"textureUniform":"source"}}})"),
           "outColor = vec4(texture(source, uv).r, float(STAR_FRAME_TIME), "
           "float(starColorState.z > 0), 0);");
    solid("overlay", R"({"fullOverwrite":true,"postProcess":true})");
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    native.set_gpu_timing_enabled(true);
    for (unsigned frame = 0; frame < 2; ++frame) {
        checked(renderer->start_frame());
        select("advance");
        quad(1, 1);
        select("display");
        quad(WIDTH, HEIGHT);
        select("overlay");
        quad(WIDTH / 2, HEIGHT, {0, 0, 0, 128});
        checked(renderer->set_scissor_rect(RectI(0, 0, WIDTH, HEIGHT / 2)));
        quad(WIDTH, HEIGHT, {0, 0, 0, 128});
        checked(renderer->set_scissor_rect({}));
        auto image = pixels();
        Pixel base{static_cast<unsigned char>(64 * (frame + 1)), 255,
                   static_cast<unsigned char>(frame * 255), 255};
        expect_pixel(image, WIDTH, WIDTH - 4, HEIGHT - 4, base);
        expect_pixel(image, WIDTH, 4, HEIGHT - 4,
                     {static_cast<unsigned char>(base[0] / 2), 127,
                      static_cast<unsigned char>(base[2] / 2), 255});
        expect_pixel(image, WIDTH, WIDTH - 4, 4,
                     {static_cast<unsigned char>(base[0] / 2), 127,
                      static_cast<unsigned char>(base[2] / 2), 255});
        if (native.gpu_timing_supported()) {
            auto timing = native.gpu_timings();
            ASSERT_TRUE(timing);
            EXPECT_GT(timing->postProcess, 0.0);
            EXPECT_NEAR(timing->total, timing->postProcess + timing->other, 1.0e-5);
        }
    }
}

TEST_F(VulkanRendererRegression, PostProcessSurfaceRequiresCurrentWorldTextureAndGeometry) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{}}})")));
    auto world = json(R"({"frameBuffer":"main",
        "effectTextures":{"materialForeground":{"textureUniform":"foreground"}},
        "effectParameters":{
            "surfaceMapOffset":{"type":"vec2","uniform":"surfaceMapOffset"},
            "surfaceMapScale":{"type":"vec2","uniform":"surfaceMapScale"},
            "enhancedLightingEnabled":{"type":"bool","uniform":"enhancedLightingEnabled"}
        }})");
    effect("world", world, "outColor = color;");
    effect("worldReflection", world, "outColor = color;");
    effect("probe", json(R"({"postProcess":true,"worldSurfaceInput":true,
        "effectTextures":{"terrain":{"textureUniform":"mapInput"}},
        "effectParameters":{
            "terrainOffset":{"type":"vec2","uniform":"tileOrigin"},
            "terrainScale":{"type":"vec2","uniform":"tileSize"}
        }})"),
           R"(
        if (starColorState.w != 0) {
            ivec2 p = ivec2(floor((gl_FragCoord.xy - tileOrigin) / tileSize));
            outColor = vec4(texelFetch(mapInput, p, 0).r, 1, 0, 1);
        } else {
            outColor = vec4(0, 0, 1, 1);
        })");
    std::array<RgbaF, 4> cells{
        {{0.25f, 0, 0, -1}, {0.5f, 0, 0, -2}, {0.75f, 0, 0, -1}, {1, 0, 0, -2}}};
    auto map = float_image({2, 2}, cells);
    auto empty = float_image({1, 1}, std::span(cells).first(1));
    auto draw = [&](char const* source, Image const& terrain, bool geometry, bool enabled) {
        checked(renderer->start_frame());
        select(source);
        checked(renderer->set_effect_parameter("enhancedLightingEnabled", enabled));
        if (enabled)
            checked(renderer->set_effect_texture("materialForeground", terrain));
        if (geometry) {
            checked(renderer->set_effect_parameter("surfaceMapOffset", Vec2F(-4, -6)));
            checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(50, 35)));
        }
        quad(WIDTH, HEIGHT);
        select("probe");
        quad(WIDTH, HEIGHT);
        return pixels();
    };
    constexpr Pixel ABSENT{0, 0, 255, 255};
    auto valid = draw("world", map, true, true);
    expect_pixel(valid, WIDTH, 45, 28, {64, 255, 0, 255});
    expect_pixel(valid, WIDTH, 46, 29, {255, 255, 0, 255});
    expect_pixel(draw("world", map, true, false), WIDTH, 45, 28, ABSENT);
    expect_pixel(draw("worldReflection", map, true, true), WIDTH, 45, 28, ABSENT);
    expect_pixel(draw("world", map, false, true), WIDTH, 45, 28, ABSENT);
    expect_pixel(draw("world", empty, true, true), WIDTH, 45, 28, ABSENT);
    EXPECT_EQ(draw("world", map, true, true), valid);
}

TEST_F(VulkanRendererRegression, WorldInputsTrackPrimaryLightAndWaterWithoutStaleFrames) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{}}})")));
    auto scene = json(R"({"frameBuffer":"main",
        "effectTextures":{"lightMap":{"textureUniform":"lightMap"}},
        "effectParameters":{
            "lightMapEnabled":{"type":"bool","uniform":"lightMapEnabled"},
            "lightMapScale":{"type":"vec2","uniform":"lightMapScale"}
        }})");
    effect("world", scene, "outColor = color;");
    effect("worldReflection", scene, "outColor = color;");
    effect("water", json(R"({"frameBuffer":"main","effectTextures":{
        "liquidMap":{"textureUniform":"liquidMap"},
        "liquidOptics":{"textureUniform":"liquidOptics"},
        "occlusionMap":{"textureUniform":"occlusionMap"}},
        "effectParameters":{"surfaceMapScale":{"type":"vec2","uniform":"surfaceMapScale"}}
    })"),
           "outColor = color;");
    effect("probe", json(R"({"postProcess":true,"worldEnvironmentInput":true,
        "worldLightInput":true,"worldLiquidInput":true,
        "worldOcclusionInput":true,"worldShadowInput":true})"),
           R"(
        float light = starWorldInputs.x * texelFetch(starLightMap, ivec2(0), 0).r;
        float liquid = starWorldInputs.y * texelFetch(starLiquidOptics, ivec2(0), 0).g;
        outColor = vec4(starSky.w * starSun.z + starWorldInputs.z, light,
                        liquid + starWorldInputs.w, 1);
    )");
    std::array<RgbaF, 1> channels{{{0.5f, 0.75f, 0, 1}}};
    auto map = float_image({1, 1}, channels);
    auto draw = [&](bool primary, bool wet, bool lit) {
        checked(renderer->start_frame());
        select(primary ? "world" : "worldReflection");
        checked(renderer->set_effect_parameter("postSun", Vec4F(0, 1, 0.25f, 1)));
        checked(renderer->set_effect_parameter("postSky", Vec4F::filled(1)));
        checked(renderer->set_effect_parameter("lightMapEnabled", lit));
        if (wet) {
            checked(renderer->set_effect_texture("lightMap", map));
            checked(renderer->set_effect_parameter("lightMapScale", Vec2F::filled(8)));
        }
        quad(WIDTH, HEIGHT);
        if (wet) {
            select("water");
            for (std::string_view key : {"liquidMap", "liquidOptics", "occlusionMap"})
                checked(renderer->set_effect_texture(key, map));
            checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F::filled(8)));
            quad(WIDTH, HEIGHT);
        }
        select("probe");
        quad(WIDTH, HEIGHT);
        return pixels();
    };
    expect_pixel(draw(true, true, true), WIDTH, 10, 10, {64, 128, 191, 255});
    expect_pixel(draw(true, false, true), WIDTH, 10, 10, {64, 128, 0, 255});
    expect_pixel(draw(true, false, false), WIDTH, 10, 10, {64, 0, 0, 255});
    expect_pixel(draw(false, false, true), WIDTH, 10, 10, {0, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, BundledWorldLightMatchesCubicReference) {
    bundled_world_light();
}

TEST_F(VulkanRendererRegression, BundledSdrMatchesLinearSceneAndTransferReference) {
    checked(renderer->set_main_hdr(false));
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));
    auto scene =
        checked(renderer->create_texture(float_image({OUTPUT_SAMPLES.size(), 1}, OUTPUT_SAMPLES)));
    Image blackWhite(2, 1);
    blackWhite.set32(0, 0, Vec4B(0, 0, 0, 255));
    blackWhite.set32(1, 0, Vec4B::filled(255));
    auto filtered = checked(
        renderer->create_texture(blackWhite, TextureAddressing::Clamp, TextureFiltering::Linear));
    Vec4B left(10, 11, 12, 255), right(150, 92, 254, 255);
    std::array<double, 3> midpoint;
    for (unsigned c = 0; c != midpoint.size(); ++c)
        midpoint[c] = (srgb_decode_reference(left[c]) + srgb_decode_reference(right[c])) * 0.5;

    for (float ev : {-2.0f, -0.625f, 0.0f, 0.375f, 2.0f}) {
        SCOPED_TRACE(testing::Message() << "EV " << ev);
        checked(renderer->set_output_settings({RenderOutputMode::Sdr, ev}));
        checked(renderer->start_frame());
        select("world");
        renderer->render(RenderQuad(scene, RectF(0, 0, WIDTH, HEIGHT / 2)));
        renderer->render(RenderQuad(filtered, RectF(0, HEIGHT / 2, 55, HEIGHT)));
        auto gradient = RenderQuad(RectF(60, HEIGHT / 2, 81, HEIGHT));
        gradient.a.color = gradient.d.color = left;
        gradient.b.color = gradient.c.color = right;
        renderer->render(std::move(gradient));
        select("interface");
        renderer->render(
            RenderQuad(RectF(WIDTH - 8, HEIGHT - 8, WIDTH, HEIGHT), Vec4B(128, 80, 16, 255)));
        auto image = pixels();
        constexpr unsigned STEP = WIDTH / OUTPUT_SAMPLES.size();
        for (unsigned i = 0; i != OUTPUT_SAMPLES.size(); ++i) {
            auto [r, g, b] = OUTPUT_SAMPLES[i];
            expect_pixel(image, WIDTH, i * STEP + STEP / 2, HEIGHT / 4,
                         sdr_reference({r, g, b}, ev));
        }
        expect_pixel(image, WIDTH, 27, HEIGHT * 3 / 4, sdr_reference({0.5, 0.5, 0.5}, ev));
        expect_pixel(image, WIDTH, 70, HEIGHT * 3 / 4, sdr_reference(midpoint, ev));
        expect_pixel(image, WIDTH, WIDTH - 4, HEIGHT - 4, {128, 80, 16, 255});
    }
}

TEST_F(VulkanRendererRegression, EmbeddedPqMatchesBt2020AndSt2084Reference) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"pq":{"hdr":"Enabled"}}})")));
    // Run the production fragment shader against a linear float input without
    // requesting an HDR swapchain on the isolated test display.
    std::string fragment(vulkan_shaders::OUTPUT_FRAGMENT);
    fragment.insert(fragment.find("void main()"), "#define starOutput regressionOutput\n");
    checked(renderer->load_effect_config("pq", json(R"({
      "frameBuffer":"pq",
      "effectParameters":{"regressionOutput":{"type":"vec4","uniform":"regressionOutput","default":[0,203,0,2]}}
    })"),
                                         {{"vertex", bundled_shader("vulkan/interface.vert")},
                                          {"fragment", String(fragment)}}));
    // Preserve 10-bit output codes through the fixture's ordinary RGBA8 capture.
    effect("readPq", json(R"({
      "includeVBTextures":false,
      "frameBufferTextures":[{"framebuffer":"pq","texture":"input"}],
      "effectTextures":{"input":{"textureUniform":"inputTexture"}}
    })"),
           R"(
      int channel = min(int(uv.y * 3.0), 2);
      int code = int(clamp(texture(inputTexture, uv)[channel], 0.0, 1.0) * 1023.0 + 0.5);
      outColor = vec4(float(code / 256) / 255.0, float(code % 256) / 255.0, 0.0, 1.0);
    )");
    constexpr std::array BOUNDARIES{0, 63, 255, 511, 767, 1022};
    constexpr unsigned SAMPLE_COUNT = OUTPUT_SAMPLES.size() + 2 * BOUNDARIES.size() + 4;
    static_assert(WIDTH % SAMPLE_COUNT == 0);
    constexpr unsigned STEP = WIDTH / SAMPLE_COUNT;
    auto sceneLevel = [](double code, double paperWhite) {
        double p = std::pow(code / 1023.0, 32.0 / 2523.0);
        double normalized =
            std::pow((p - 3424.0 / 4096.0) / (2413.0 / 128.0 - (2392.0 / 128.0) * p),
                     16384.0 / 2610.0);
        return static_cast<float>(normalized * 10000.0 / paperWhite);
    };

    for (float paperWhite : {80.0f, 203.0f, 500.0f}) {
        SCOPED_TRACE(testing::Message() << "paper white " << paperWhite << " nits");
        std::array<RgbF, SAMPLE_COUNT> samples;
        auto extra = std::ranges::copy(OUTPUT_SAMPLES, samples.begin()).out;
        // Invert ST 2084 for neutral inputs on each side of each rounding boundary.
        for (int boundary : BOUNDARIES) {
            for (double offset : {-0.125, 0.125}) {
                float level = sceneLevel(boundary + 0.5 + offset, paperWhite);
                *extra++ = {level, level, level};
            }
        }
        // These clip only R, G, B, or R and G after the Rec. 2020 matrix.
        float peak = 10000.0f / paperWhite;
        *extra++ = {2.0f * peak, 0.0f, 0.0f};
        *extra++ = {0.0f, 2.0f * peak, 0.0f};
        *extra++ = {0.0f, 0.0f, 2.0f * peak};
        *extra = {1.6f * peak, 1.2f * peak, 0.25f * peak};

        auto scene = checked(renderer->create_texture(float_image({SAMPLE_COUNT, 1}, samples)));
        checked(renderer->start_frame());
        select("pq");
        checked(renderer->set_effect_parameter("regressionOutput", Vec4F(0, paperWhite, 0, 2)));
        renderer->render(RenderQuad(scene, RectF(0, 0, WIDTH, HEIGHT)));
        select("readPq");
        quad(WIDTH, HEIGHT);
        auto image = pixels();
        for (unsigned i = 0; i != samples.size(); ++i) {
            for (unsigned c = 0; c != 3; ++c) {
                SCOPED_TRACE(testing::Message() << "sample " << i << ", channel " << c);
                auto sample = image[((2 * c + 1) * HEIGHT / 6) * WIDTH + i * STEP + STEP / 2];
                int code = 256 * sample[0] + sample[1];
                int expected =
                    static_cast<int>(std::lround(1023.0 * pq_reference(samples[i], c, paperWhite)));
                EXPECT_LE(std::abs(code - expected), 1);
            }
        }
    }
}

TEST_F(VulkanRendererRegression, GroupedTextureKeepsPixelsBeyondTheBorderedPageLimit) {
    auto group = checked(renderer->create_texture_group(TextureGroupSize::Small));
    for (unsigned width : {1022u, 1023u}) {
        auto source = Image::filled({width, 1}, {255, 0, 0, 255});
        source.set32(width - 1, 0, {0, 255, 0, 255});
        auto texture = checked(group->create(source));
        EXPECT_EQ(texture->size(), source.size());
        checked(renderer->start_frame());
        renderer->render(RenderQuad(texture, Vec2F(1.0f - width, 0), 1.0f));
        expect_pixel(pixels(), WIDTH, 0, 0, {0, 255, 0, 255});
    }
}

class CellTestAtlas final : public TextureAtlasSet<unsigned> {
public:
    using TextureAtlasSet::TextureAtlasSet;
    unsigned created = 0;
    bool rejectCopy = false;
    Image* copiedPixels = nullptr;
private:
    std::expected<unsigned, StarException> create_atlas_texture(Vec2U const&,
                                                                PixelFormat) override {
        return ++created;
    }
    void destroy_atlas_texture(unsigned const&) override {}
    std::expected<void, StarException> copy_atlas_pixels(unsigned const&, Vec2U const&,
                                                         Image const& pixels) override {
        if (rejectCopy)
            return std::unexpected(StarException("Rejected pixel upload"));
        if (copiedPixels)
            *copiedPixels = pixels;
        return {};
    }
};

TEST(TextureAtlasCells, FailedPlacementLeavesTheNextRegionAvailable) {
    CellTestAtlas atlas(2, 4), foreign(2, 4);
    Image full(8, 8), bordered(6, 6), strip(2, 8);
    EXPECT_FALSE(atlas.add_texture(Image(7, 6)));
    EXPECT_EQ(atlas.created, 0u);
    EXPECT_EQ(atlas.total_atlases(), 0u);
    EXPECT_FALSE(atlas.fits_texture({std::numeric_limits<unsigned>::max(), 1}));
    atlas.rejectCopy = true;
    EXPECT_FALSE(atlas.add_texture(full, false));
    EXPECT_EQ(atlas.total_atlases(), 0u);
    atlas.rejectCopy = false;
    auto first = checked(atlas.add_texture(strip, false));
    EXPECT_EQ(first->atlas_texture_coordinates(), RectU(0, 0, 2, 8));
    EXPECT_FLOAT_EQ(atlas.average_fill_level(), 0.25f);
    atlas.rejectCopy = true;
    EXPECT_FALSE(atlas.add_texture(strip, false));
    EXPECT_FALSE(foreign.free_texture(first));
    EXPECT_EQ(atlas.total_textures(), 1u);
    EXPECT_FLOAT_EQ(atlas.average_fill_level(), 0.25f);
    atlas.rejectCopy = false;
    auto second = checked(atlas.add_texture(strip, false));
    EXPECT_EQ(second->atlas_texture_coordinates(), RectU(2, 0, 4, 8));
    checked(atlas.free_texture(first));
    EXPECT_FALSE(atlas.free_texture(first));
    checked(atlas.free_texture(second));
    EXPECT_FLOAT_EQ(atlas.average_fill_level(), 0.0f);
    auto filled = checked(atlas.add_texture(bordered));
    EXPECT_EQ(filled->atlas_texture_coordinates(), RectU(1, 1, 7, 7));
    EXPECT_FLOAT_EQ(atlas.average_fill_level(), 1.0f);
    EXPECT_EQ(atlas.total_atlases(), 1u);
}

TEST(TextureAtlasCells, CandidateSuffixKeepsItsPageAndFirstFitOrder) {
    CellTestAtlas atlas(1, 8);
    atlas.set_texture_fit_tries(0);
    for (unsigned width : {7u, 6u, 4u, 2u})
        checked(atlas.add_texture(Image(width, 8), false));
    atlas.set_texture_fit_tries(3);
    auto first = checked(atlas.add_texture(Image(1, 8), false));
    EXPECT_EQ(first->atlas_texture(), 2u);
    EXPECT_EQ(first->atlas_texture_coordinates(), RectU(6, 0, 7, 8));
    // Neither seven-column page can fit this strip; the four-column page can.
    auto second = checked(atlas.add_texture(Image(3, 8), false));
    EXPECT_EQ(second->atlas_texture(), 3u);
    EXPECT_EQ(second->atlas_texture_coordinates(), RectU(4, 0, 7, 8));
    EXPECT_EQ(atlas.total_atlases(), 4u);
}

TEST(TextureAtlasCells, UnlockingMovesOnlyMovableAllocationsWithTheirPixels) {
    CellTestAtlas atlas(2, 6);
    auto left = checked(atlas.add_texture(Image(6, 12), false));
    auto right = checked(atlas.add_texture(Image(6, 12), false));
    auto fixed = checked(atlas.add_texture(Image(2, 4), true, CellTestAtlas::Placement::Fixed));
    constexpr std::array<Vec4B, 4> COLORS{Vec4B(255, 0, 0, 255), Vec4B(0, 255, 0, 255),
                                          Vec4B(0, 0, 255, 255), Vec4B(255, 255, 0, 255)};
    auto movable = [&] {
        Image pixels(2, 2);
        for (unsigned y = 0; y < 2; ++y)
            for (unsigned x = 0; x < 2; ++x)
                pixels.set32(x, y, COLORS[y * 2 + x]);
        return checked(atlas.add_texture(pixels));
    }();
    ASSERT_NE(fixed->atlas_texture(), left->atlas_texture());
    ASSERT_EQ(movable->atlas_texture(), fixed->atlas_texture());
    auto fixedPage = fixed->atlas_texture();
    auto fixedCoords = fixed->atlas_texture_coordinates();
    auto originalCoords = movable->atlas_texture_coordinates();
    checked(atlas.free_texture(right));

    Image relocated;
    atlas.copiedPixels = &relocated;
    movable->set_locked(true);
    fixed->set_locked(false);
    checked(atlas.compression_pass());
    EXPECT_EQ(movable->atlas_texture(), fixedPage);
    EXPECT_EQ(movable->atlas_texture_coordinates(), originalCoords);
    EXPECT_EQ(fixed->atlas_texture(), fixedPage);
    EXPECT_EQ(fixed->atlas_texture_coordinates(), fixedCoords);
    EXPECT_TRUE(relocated.empty());

    movable->set_locked(false);
    checked(atlas.compression_pass());
    EXPECT_EQ(movable->atlas_texture(), left->atlas_texture());
    EXPECT_EQ(movable->atlas_texture_coordinates(), RectU(7, 1, 9, 3));
    EXPECT_EQ(movable->image_size(), Vec2U(2, 2));
    EXPECT_EQ(fixed->atlas_texture(), fixedPage);
    EXPECT_EQ(fixed->atlas_texture_coordinates(), fixedCoords);
    ASSERT_EQ(relocated.size(), Vec2U(4, 4));
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 4; ++x)
            EXPECT_EQ(checked(relocated.get_rgb(x, y)), COLORS[(y >= 2) * 2 + (x >= 2)]);

    checked(atlas.free_texture(fixed));
    EXPECT_TRUE(fixed->expired());
    EXPECT_EQ(fixed->image_size(), Vec2U(2, 4));
    EXPECT_EQ(fixed->atlas_texture_coordinates(), fixedCoords);
    atlas.set_texture_fit_tries(1);
    auto replacement =
        checked(atlas.add_texture(Image(2, 4), true, CellTestAtlas::Placement::Fixed));
    EXPECT_EQ(replacement->atlas_texture(), fixedPage);
    EXPECT_EQ(replacement->atlas_texture_coordinates(), fixedCoords);
    atlas.reset();
    EXPECT_TRUE(replacement->expired());
    EXPECT_EQ(replacement->image_size(), Vec2U(2, 4));
    EXPECT_TRUE(movable->expired());
    EXPECT_EQ(movable->image_size(), Vec2U(2, 2));
    EXPECT_EQ(right->image_size(), Vec2U(6, 12));
}

TEST_F(VulkanRendererRegression, ReleasedAtlasUploadsDoNotOverwriteReusedCells) {
    // Both equal and cross-shaped padded extents reuse the first allocation's
    // origin. The latter cannot be repaired by deduplicating exact rectangles.
    for (auto sizes :
         {std::pair{Vec2U(9, 9), Vec2U(9, 9)}, std::pair{Vec2U(13, 7), Vec2U(7, 13)},
          std::pair{Vec2U(7, 13), Vec2U(13, 7)}, std::pair{Vec2U(24, 24), Vec2U(8, 16)}}) {
        auto group = checked(
            renderer->create_texture_group(TextureGroupSize::Small, TextureFiltering::Nearest));
        auto abandoned = checked(
            group->create(Image::filled(sizes.first, Vec4B(255, 0, 0, 255), PixelFormat::RGBA32)));
        abandoned.reset();  // No draw has submitted its pending upload.
        auto replacement = checked(
            group->create(Image::filled(sizes.second, Vec4B(0, 255, 0, 255), PixelFormat::RGBA32)));
        checked(renderer->start_frame());
        renderer->render(RenderQuad(replacement, RectF(0, 0, WIDTH, HEIGHT)));
        auto image = pixels();
        for (auto point : {std::pair{2u, 2u}, std::pair{WIDTH / 2, HEIGHT / 2},
                           std::pair{WIDTH - 3, HEIGHT - 3}})
            expect_pixel(image, WIDTH, point.first, point.second, {0, 255, 0, 255});
        EXPECT_EQ(vk.errors.load(), 0u)
            << "Atlas reuse must also be synchronization-validation clean";
    }
}

TEST_F(VulkanRendererRegression, TargetViewportCoversDividedFixedAndWindowAfterResize) {
    checked(renderer->load_config(
        json(R"({"frameBuffers":{"divided":{"sizeDiv":2},"fixed":{"size":[24,16]}}})")));
    solid("divided", R"({"includeVBTextures":false,"frameBuffer":"divided"})");
    solid("fixed", R"({"includeVBTextures":false,"frameBuffer":"fixed"})");
    solid("dividedToWindow", R"({"includeVBTextures":false,"blitFrameBuffer":"divided"})");
    solid("fixedToWindow", R"({"includeVBTextures":false,"blitFrameBuffer":"fixed"})");
    solid("window", R"({"includeVBTextures":false})");

    auto draw = [&](Vec2U size) {
        checked(renderer->start_frame());
        select("divided");
        pattern(size[0] / 2, size[1] / 2);
        select("divided");
        pattern(size[0] / 2, size[1] / 2);
        select("dividedToWindow");
        expect_pattern(pixels(size[0], size[1]), size[0], size[1]);

        checked(renderer->start_frame());
        select("fixed");
        pattern(24, 16);
        select("fixedToWindow");
        expect_pattern(pixels(size[0], size[1]), size[0], size[1]);

        checked(renderer->start_frame());
        select("window");
        pattern(size[0], size[1]);
        expect_pattern(pixels(size[0], size[1]), size[0], size[1]);
    };
    draw({WIDTH, HEIGHT});
    resize({80, 48});
    draw({80, 48});
}

TEST_F(VulkanRendererRegression, BlitsScaleBothDirectionsAndRetainMsaaHdr) {
    VkPhysicalDeviceFeatures features;
    vkGetPhysicalDeviceFeatures(vk.physical, &features);
    auto supportsMsaa = [&](bool hdr) {
        VkImageFormatProperties properties;
        return features.sampleRateShading &&
               vkGetPhysicalDeviceImageFormatProperties(vk.physical,
                                                        hdr ? VK_FORMAT_R16G16B16A16_SFLOAT
                                                            : VK_FORMAT_R8G8B8A8_UNORM,
                                                        VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                        VK_IMAGE_USAGE_SAMPLED_BIT |
                                                            VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                            VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                                        hdr ? 0
                                                            : VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT,
                                                        &properties) == VK_SUCCESS &&
               (properties.sampleCounts & VK_SAMPLE_COUNT_4_BIT);
    };
    for (unsigned samples : {0u, 4u}) {
        for (bool hdr : {false, true}) {
            if (samples && !supportsMsaa(hdr))
                continue;
            for (bool fixed : {false, true}) {
                SCOPED_TRACE(testing::Message()
                             << "samples=" << samples << " hdr=" << hdr << " fixed=" << fixed);
                checked(renderer->set_multi_sampling(samples));
                auto config =
                    std::string("{\"frameBuffers\":{\"small\":{\"textureFiltering\":\"linear\",") +
                    (fixed ? "\"size\":[24,16]," : "\"sizeDiv\":2,") + "\"hdr\":\"" +
                    (hdr ? "Enabled" : "Disabled") + "\"},\"large\":{\"hdr\":\"" +
                    (hdr ? "Enabled" : "Disabled") + "\"}}}";
                checked(renderer->load_config(checked(Json::parse(String(config)))));
                solid("small", R"({"includeVBTextures":false,"frameBuffer":"small"})");
                solid("large", R"({"includeVBTextures":false,"frameBuffer":"large"})");
                solid("smallToWindow", R"({"includeVBTextures":false,"blitFrameBuffer":"small"})");
                solid(
                    "largeToSmall",
                    R"({"includeVBTextures":false,"frameBuffer":"small","blitFrameBuffer":"large"})");
                solid("largeToWindow", R"({"includeVBTextures":false,"blitFrameBuffer":"large"})");
                checked(renderer->start_frame());
                select("small");
                pattern(fixed ? 24 : 48, fixed ? 16 : 32);
                select("smallToWindow");
                auto enlarged = pixels();
                expect_pattern(enlarged);
                // Copy passes use the white image's nearest sampler, not the source's linear one.
                expect_pixel(enlarged, WIDTH, WIDTH / 2 - 1, HEIGHT / 4, {255, 0, 0, 255});
                expect_pixel(enlarged, WIDTH, WIDTH / 2, HEIGHT / 4, {0, 255, 0, 255});
                checked(renderer->start_frame());
                select("large");
                pattern(WIDTH, HEIGHT);
                select("largeToSmall");
                select("smallToWindow");
                expect_pattern(pixels());
                checked(renderer->start_frame());
                select("large");
                pattern(WIDTH, HEIGHT);
                select("largeToWindow");  // Original same-sized MSAA resolve path.
                expect_pattern(pixels());
            }
        }
    }
}

TEST_F(VulkanRendererRegression, FramebufferSamplerSizeRefreshesAfterResizeAndSameEffectReselect) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"scene":{"sizeDiv":2}},
        "textures":{"input":{"initialSize":[3,2]}}})")));
    checked(renderer->set_shared_texture("input", Image::filled({1, 1}, Vec4B::filled(255))));
    solid("seed", R"({"includeVBTextures":false,"frameBuffer":"scene"})");
    auto input = json(
        R"({"includeVBTextures":false,"frameBufferTextures":[{"framebuffer":"scene","texture":"input"}],"effectTextures":{"input":{"textureUniform":"inputTexture","textureSizeUniform":"inputSize"}}})");
    effect("size", input, "outColor = vec4(inputSize / 128.0, texture(inputTexture, uv).b, 1);");
    checked(renderer->start_frame());
    select("seed");
    quad(48, 32, {0, 0, 64, 255});
    select("size");
    quad(WIDTH, HEIGHT);
    expect_pixel(pixels(), WIDTH, 70, 40, {96, 64, 64, 255});

    resize({80, 48});
    checked(renderer->start_frame());
    select("seed");
    quad(40, 24, {0, 0, 128, 255});
    select("size");
    quad(80, 48);
    select("size");  // An ordinary same-effect reselect keeps the resized source.
    quad(80, 48);
    expect_pixel(pixels(80, 48), 80, 60, 36, {80, 48, 128, 255});
}

}  // namespace
