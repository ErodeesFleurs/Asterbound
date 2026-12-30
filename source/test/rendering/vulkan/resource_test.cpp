#include <vulkan/vulkan.h>
#include "imgui.h"
#include "gtest/gtest.h"

import std;
import star.assets;
import star.application;
import star.asset_path;
import star.asset_texture_group;
import star.font;
import star.font_texture_group;
import star.format;
import star.renderer;
import star.resource_budget;
import star.renderer_vulkan;
import star.texture_atlas;
import star.logging;
import star.json;
import star.string;
import star.image;
import star.vector;
import star.version;
import star.rect;
import star.content_runtime;
import star.effect_loader;
import star.ref_ptr;
import star.root;
import star.main_thread_dispatcher;
import star.threaded_renderer;
import star.test_vulkan;

using namespace Star;
using namespace vulkan_test;

namespace {
class AtlasBorderCapture final : public TextureAtlasSet<unsigned> {
public:
    using TextureAtlasSet::TextureAtlasSet;
    Image upload;
private:
    std::expected<unsigned, StarException> create_atlas_texture(Vec2U const&,
                                                                PixelFormat) override {
        return 1;
    }
    void destroy_atlas_texture(unsigned const&) override {}
    std::expected<void, StarException> copy_atlas_pixels(unsigned const&, Vec2U const&,
                                                         Image const& image) override {
        upload = image;
        return {};
    }
};

TEST(TextureAtlasBorder, ExtendsEveryPixelInNativeAndConvertedImages) {
    constexpr Pixel PIXELS[] = {{17, 29, 43, 0},      {55, 67, 79, 81},     {93, 105, 117, 129},
                                {131, 143, 155, 167}, {179, 191, 203, 215}, {227, 239, 251, 0}};
    for (auto const& [size, format] :
         {std::pair{Vec2U(1, 1), PixelFormat::RGBA32}, std::pair{Vec2U(1, 4), PixelFormat::RGBA32},
          std::pair{Vec2U(4, 1), PixelFormat::RGBA32}, std::pair{Vec2U(3, 2), PixelFormat::RGBA32},
          std::pair{Vec2U(3, 2), PixelFormat::RGB24}, std::pair{Vec2U(3, 2), PixelFormat::BGR24},
          std::pair{Vec2U(3, 2), PixelFormat::BGRA32}, std::pair{Vec2U(3, 2), PixelFormat::RGB_F},
          std::pair{Vec2U(3, 2), PixelFormat::RGBA_F}}) {
        auto [width, height] = std::pair(size[0], size[1]);
        SCOPED_TRACE(testing::Message() << width << 'x' << height << ", format " << int(format));
        Image source(size, format);
        auto channels = source.bytes_per_pixel();
        if (channels > 4) {
            // The byte-based atlas conversion reads float-format pixels as transparent black.
            std::ranges::fill(source.span(), 0x3f);
        } else {
            for (unsigned i = 0; i < width * height; ++i) {
                auto pixel = PIXELS[i];
                if (format == PixelFormat::BGRA32 || format == PixelFormat::BGR24)
                    std::swap(pixel[0], pixel[2]);
                std::copy_n(pixel.begin(), channels, source.span().subspan(i * channels).begin());
            }
        }

        AtlasBorderCapture atlas(8, 1);
        auto added = atlas.add_texture(source);
        ASSERT_TRUE(added) << added.error().what();
        ASSERT_EQ(atlas.upload.pixel_format(), PixelFormat::RGBA32);
        ASSERT_EQ(atlas.upload.size(), Vec2U(width + 2, height + 2));
        std::vector<std::uint8_t> expected;
        for (unsigned y = 0; y < height + 2; ++y) {
            for (unsigned x = 0; x < width + 2; ++x) {
                auto row = std::clamp(y, 1u, height) - 1;
                auto column = std::clamp(x, 1u, width) - 1;
                auto pixel = channels > 4 ? Pixel{} : PIXELS[row * width + column];
                if (channels == 3)
                    pixel[3] = 255;
                expected.insert(expected.end(), pixel.begin(), pixel.end());
            }
        }
        auto bytes = atlas.upload.span();
        EXPECT_EQ(std::vector(bytes.begin(), bytes.end()), expected);
    }
}

TEST(TextureAtlasBorder, RejectsUnrepresentableAtlasBeforeUpload) {
    constexpr auto MAX = std::numeric_limits<unsigned>::max();
    AtlasBorderCapture wrappedExtent(MAX, 2);
    AtlasBorderCapture oversizedGrid(1, MAX);
    Image source(1, 1, PixelFormat::RGBA32);
    EXPECT_FALSE(wrappedExtent.add_texture(source, false));
    EXPECT_FALSE(oversizedGrid.add_texture(source, false));
    EXPECT_TRUE(wrappedExtent.upload.empty());
    EXPECT_TRUE(oversizedGrid.upload.empty());
}

TEST(TextureAtlasBorder, RejectsEmptyInputAndImagesThatOnlyFitWithoutBorder) {
    AtlasBorderCapture atlas(4, 1);
    EXPECT_FALSE(atlas.add_texture(Image{}));
    Image source(3, 1, PixelFormat::RGBA32);
    EXPECT_FALSE(atlas.add_texture(source));
    ASSERT_TRUE(atlas.add_texture(source, false));
    EXPECT_EQ(atlas.upload.size(), source.size());
}

TEST_F(VulkanRendererRegression, ThreadedShaderLoadReportsFailureAndAllowsOrderedRetry) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    StringMap<String> stages{{"vertex", String(std::string_view(gVkVertex))}};
    auto config = json("{}");
    checked(frontend.set_scissor_rect(RectI(2, 3, 14, 17)));
    EXPECT_FALSE(frontend.load_effect_config("retry", config, stages));
    EXPECT_EQ(renderer->scissor_rect(), RectI(2, 3, 14, 17));
    EXPECT_FALSE(checked(frontend.switch_effect_config("retry")));
    stages["fragment"] = "#version 450\nlayout(location=0) out vec4 outColor;"
                         "void main(){outColor=vec4(1);}";
    auto retry = std::async(std::launch::async,
                            [&] { return frontend.load_effect_config("retry", config, stages); });
    while (retry.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        dispatcher.drain();
        std::this_thread::yield();
    }
    checked(retry.get());
    EXPECT_TRUE(checked(frontend.switch_effect_config("retry")));
    checked(frontend.set_scissor_rect({}));
    checked(frontend.load_effect_config("again", config, stages));
    EXPECT_FALSE(renderer->scissor_rect());
}

TEST_F(VulkanRendererRegression, ThreadedFrameSettingsStopAtFirstErrorAndAllowRetry) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(frontend.load_config(json(R"({"frameBuffers":{"main":{"hdr":"FromSetting"}}})")));
    checked(frontend.start_frame());
    checked(frontend.set_frame_settings(0, false));
    auto before = frontend.surface_effect_revision();
    auto clip = RectI(2, 3, 14, 17);
    checked(frontend.set_scissor_rect(clip));

    // Invalid sampling must report synchronously after preceding state changes,
    // without rebuilding the HDR target or poisoning the in-progress frame.
    auto rejected = frontend.set_frame_settings(3, true);
    ASSERT_FALSE(rejected);
    EXPECT_NE(rejected.error().what().find("power of two"), std::string::npos);
    EXPECT_EQ(renderer->scissor_rect(), clip);
    EXPECT_EQ(renderer->surface_effect_revision(), before);
    checked(frontend.set_frame_settings(0, true));
    EXPECT_NE(frontend.surface_effect_revision(), before);
    EXPECT_EQ(frontend.surface_effect_revision(), renderer->surface_effect_revision());

    checked(frontend.finish_frame());
    auto ticket = frontend.frame_ticket();
    checked(frontend.consume_frame(ticket));
    ImDrawData empty;
    EXPECT_TRUE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(frontend.retire(ticket));
}

TEST_F(VulkanRendererRegression, ThreadedFramePreferencesFollowChangesAndBackendReset) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(frontend.load_config(json(R"({"frameBuffers":{"main":{"hdr":"FromSetting"}}})")));
    RenderPreferences prefs;
    prefs.hdr = false;
    checked(frontend.start_frame());
    checked(prefs.apply_frame_settings(frontend));
    auto before = renderer->surface_effect_revision();
    auto clip = RectI(2, 3, 14, 17);
    checked(frontend.set_scissor_rect(clip));
    checked(prefs.apply_frame_settings(frontend));
    EXPECT_FALSE(renderer->scissor_rect());  // Unchanged preferences leave queued work alone.
    prefs.hdr = true;
    checked(prefs.apply_frame_settings(frontend));
    EXPECT_EQ(renderer->scissor_rect(), clip);
    EXPECT_NE(renderer->surface_effect_revision(), before);

    checked(frontend.set_main_hdr(false));
    before = renderer->surface_effect_revision();
    prefs.reset_backend();
    checked(prefs.apply_frame_settings(frontend));
    EXPECT_NE(renderer->surface_effect_revision(), before);
    checked(frontend.finish_frame());
    auto ticket = frontend.frame_ticket();
    checked(frontend.consume_frame(ticket));
    ImDrawData empty;
    EXPECT_TRUE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(frontend.retire(ticket));
}

TEST_F(VulkanRendererRegression, ThreadedGetterRetainsAsynchronousFailure) {
    effect("probe", json(R"({
        "effectParameters":{
            "value":{"type":"int","uniform":"probeValue","default":37,"scriptable":true},
            "mode":{"type":"int","uniform":"probeMode","default":1}
        }
    })"),
           "outColor = vec4(float(probeValue + probeMode));");
    select("probe");
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    auto const value = std::optional<RenderEffectParameter>{37};
    auto const rect = RectI(2, 3, 14, 17);
    checked(frontend.set_scissor_rect(rect));
    EXPECT_EQ(frontend.get_effect_scriptable_parameter("probe", "value"), value);
    EXPECT_EQ(renderer->scissor_rect(), rect);
    EXPECT_FALSE(frontend.get_effect_scriptable_parameter("probe", "missing"));

    checked(frontend.set_effect_parameter("mode", false));
    auto failure = frontend.drain();
    ASSERT_FALSE(failure);
    auto const firstError = failure.error().what();
    EXPECT_NE(firstError.find("'mode' parameter type mismatch"), std::string::npos);

    EXPECT_EQ(frontend.get_effect_scriptable_parameter("probe", "value"), value);
    auto next = frontend.set_main_hdr(false);
    ASSERT_FALSE(next);
    EXPECT_EQ(next.error().what(), firstError);
}

TEST_F(VulkanRendererRegression, ThreadedNestedClipsRespectPendingInterfaceDraws) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "clips", json("{}"), "outColor = color;");
    checked(threaded.start_frame());
    ASSERT_TRUE(checked(threaded.switch_effect_config("clips")));
    RectF screen(0, 0, WIDTH, HEIGHT);
    for (unsigned i = 0; i < 3; ++i) {
        checked(threaded.set_scissor_rect(RectI(0, 0, WIDTH, HEIGHT)));
        checked(threaded.set_scissor_rect(RectI(i * 32, 0, (i + 1) * 32, HEIGHT)));
        Vec4B color{0, 0, 0, 255};
        color[i] = 255;
        threaded.render(RenderQuad(screen, color));
    }
    checked(threaded.set_scissor_rect({}));
    checked(threaded.finish_frame());
    auto ticket = threaded.frame_ticket();
    checked(threaded.consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded.retire(ticket));
    expect_pixel(frame, WIDTH, 31, 32, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 32, 32, {0, 255, 0, 255});
    expect_pixel(frame, WIDTH, 64, 32, {0, 0, 255, 255});
    EXPECT_FALSE(renderer->scissor_rect());
}

TEST_F(VulkanRendererRegression, ThreadedGetterRejectsPendingFrame) {
    effect("probe", json(R"({
        "effectParameters":{
            "value":{"type":"int","uniform":"probeValue","default":37,"scriptable":true}
        }
    })"),
           "outColor = vec4(float(probeValue));");
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(frontend.start_frame());
    checked(frontend.finish_frame());
    auto const ticket = frontend.frame_ticket();

    EXPECT_FALSE(frontend.get_effect_scriptable_parameter("probe", "value"));
    auto result = frontend.consume_frame(ticket);
    ASSERT_FALSE(result);
    auto const firstError = result.error().what();
    EXPECT_NE(firstError.find("before pending frame consumption"), std::string::npos);
    EXPECT_FALSE(frontend.retire(ticket));
}

TEST_F(VulkanRendererRegression, ThreadedGetterAfterReleaseReturnsNoValue) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(frontend.release_resources());

    EXPECT_FALSE(frontend.get_effect_scriptable_parameter("probe", "value"));
    auto next = frontend.set_main_hdr(false);
    ASSERT_FALSE(next);
    EXPECT_NE(next.error().what().find("renderer has been released"), std::string::npos);
}

TEST_F(VulkanRendererRegression, ApplicationRebindsRendererBeforeFallibleInitialization) {
    MainThreadDispatcher dispatcher;
    auto first = std::make_shared<ThreadedRenderer>(renderer, dispatcher);
    auto second = std::make_shared<ThreadedRenderer>(renderer, dispatcher);
    class BindingApplication final : public Application {
    public:
        explicit BindingApplication(Logger& logger) : logger_(logger) {}

        Logger& logger() const override {
            return logger_;
        }
        Renderer const* initialized = nullptr;
        bool fail = false;
    private:
        std::expected<void, StarException> render_init() override {
            initialized = renderer().get();
            if (fail)
                return std::unexpected(StarException("renderer binding failure"));
            return {};
        }

        Logger& logger_;
    } application(logger);

    ASSERT_TRUE(application.initialize_renderer(first));
    EXPECT_EQ(application.initialized, first.get());
    std::weak_ptr<Renderer> previous = first;
    first.reset();

    application.fail = true;
    auto result = application.initialize_renderer(second);
    ASSERT_FALSE(result);
    EXPECT_NE(result.error().what().find("renderer binding failure"), std::string::npos);
    EXPECT_EQ(application.initialized, second.get());
    EXPECT_EQ(application.renderer(), second);
    EXPECT_TRUE(previous.expired());
}

TEST_F(VulkanRendererRegression, ShaderFallbackUsesUnshadowedStagesAndLibraries) {
    TileTestAssets base, mod;
    base.write_asset("_metadata", std::format(R"({{"name":"asterbound_base","version":"{}"}})",
                                              BUNDLED_ASSETS_VERSION));
    mod.write_asset("_metadata", R"({"name":"legacy_fx"})");
    for (auto file :
         {"world.config", "vulkan/world.vert", "vulkan/world.frag", "vulkan/surface_receiver.glsl"})
        base.write_effect(file, bundled_shader(String(std::string_view(file))).utf8());
    mod.write_effect("world.frag", "#version 140\nvoid main(){}");
    mod.write_effect("vulkan/world.vert", "shadowed vertex");
    mod.write_effect("vulkan/surface_receiver.glsl", "shadowed library");
    auto root = mod.open_root({}, base.directory());
    auto assets = checked(root->assets());
    auto config =
        json(R"({"frameBuffers":{"main":{},"waterReflection":{},"waterSpriteOcclusion":{}}})");
    checked(renderer->load_config(config));
    auto buffers = checked(config.get("frameBuffers"));
    EffectLoader strict(*assets, *renderer, logger, buffers, true);
    auto failure = strict.load_core("world");
    ASSERT_FALSE(failure);
    EXPECT_TRUE(failure.error().is<ShaderIncompatible>());
    EXPECT_NE(failure.error().what().find("legacy_fx"), std::string::npos);
    EXPECT_NE(failure.error().what().find("world.frag"), std::string::npos);
    EffectLoader loader(*assets, *renderer, logger, buffers, false);
    checked(loader.load_core("world", "", "", true));
    checked(loader.load_core("worldReflection", "world", "waterReflection", true));
    EXPECT_TRUE(loader.degraded());
    EXPECT_TRUE(renderer->can_cull_surface_passes(false));
    EXPECT_TRUE(checked(renderer->switch_effect_config("worldReflection")));
    EXPECT_TRUE(checked(renderer->switch_effect_config("world")));

    mod.write_effect("world.config", R"({"effectShaders":{"fragment":"world.frag"},
        "effectParameters":{"invalid":{"uniform":"data[3]"}}})");
    checked(root->hot_reload());
    auto replaced = checked(root->assets());
    EffectLoader overrideLoader(*replaced, *renderer, logger, buffers, false);
    checked(overrideLoader.load_core("world"));
    EXPECT_TRUE(overrideLoader.degraded());
    base.write_effect("vulkan/world.vert", "damaged bundled vertex");
    checked(root->hot_reload());
    auto damaged = checked(root->assets());
    EffectLoader broken(*damaged, *renderer, logger, buffers, false);
    EXPECT_FALSE(broken.load_core("world"));
}

TEST_F(VulkanRendererRegression, SurfaceReconfigurationPreservesLiveGradingUntilAssetReload) {
    auto grading = json(R"({"effectParameters":{"gain":{
        "type":"float","uniform":"gain","default":0.25,"scriptable":true}}})");
    auto install = [&](bool retain) {
        checked(renderer->load_config(retain ? json(R"({"frameBuffers":{"mask":{}},
                                                       "retainScriptableValues":true})")
                                             : json(R"({"frameBuffers":{}})")));
        effect("grade", grading, "outColor = vec4(gain, 0.0, 0.0, 1.0);");
    };
    auto draw = [&](unsigned red) {
        checked(renderer->start_frame());
        select("grade");
        quad(WIDTH, HEIGHT);
        expect_pixel(pixels(), WIDTH, WIDTH / 2, HEIGHT / 2,
                     {static_cast<std::uint8_t>(red), 0, 0, 255});
    };
    install(false);
    checked(renderer->set_effect_scriptable_parameter("grade", "gain", 0.75f));
    install(true);
    draw(191);
    install(false);
    draw(64);
}

TEST_F(VulkanRendererRegression, ShaderFallbackIsolatesDependentLayersAndRetriesOnReload) {
    TileTestAssets mod;
    mod.write_effect("pass.vert", gVkVertex);
    mod.write_effect("pass.frag",
                     "#version 450\nlayout(location=0) out vec4 c;void main(){c=vec4(1);}");
    constexpr auto VALID = R"({"frameBuffer":"first",
        "effectParameters":{"amount":{"uniform":"amount","type":"float","scriptable":true,"default":1.0}},
        "effectShadersVulkan":{"vertex":"pass.vert","fragment":"pass.frag"}})";
    mod.write_effect("source.config",
                     R"({"frameBuffer":"first","effectShaders":{"vertex":"legacy.vert"}})");
    mod.write_effect("middle.config", R"({"frameBuffer":"next","blitFrameBuffer":"first",
        "effectShadersVulkan":{"vertex":"pass.vert","fragment":"pass.frag"}})");
    mod.write_effect("final.config", R"({"frameBuffer":"main",
        "frameBufferTextures":[{"framebuffer":"next","texture":"scene"}],
        "effectTextures":{"scene":{"textureUniform":"scene"}},
        "effectShadersVulkan":{"vertex":"pass.vert","fragment":"pass.frag"}})");
    mod.write_effect("independent.config", R"({"frameBuffer":"main","blitFrameBuffer":"main",
        "effectShadersVulkan":{"vertex":"pass.vert","fragment":"pass.frag"}})");
    mod.write_effect("bad.config", R"({"effectShadersVulkan":{"vertex":"pass.vert",
        "fragment":"#version 450\nnot valid GLSL"}})");
    auto root = mod.open_root();
    auto config = json(R"({"frameBuffers":{"main":{},"first":{},"next":{}}})");
    auto buffers = checked(config.get("frameBuffers"));
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    auto reload = [&](bool expected) {
        auto assets = checked(root->assets());
        checked(frontend.load_config(config));
        EffectLoader loader(*assets, frontend, logger, buffers, false);
        EXPECT_EQ(checked(loader.load_layer({"source"}, "producer")), expected);
        EXPECT_EQ(checked(loader.load_layer({"middle"}, "blit")), expected);
        EXPECT_EQ(checked(loader.load_layer({"final"}, "composite")), expected);
        EXPECT_TRUE(checked(loader.load_layer({"independent"}, "unrelated")));
        EXPECT_EQ(loader.degraded(), !expected);
        EXPECT_EQ(checked(frontend.switch_effect_config("final")), expected);
        EXPECT_EQ(frontend.get_effect_scriptable_parameter("source", "amount").has_value(),
                  expected);
        EXPECT_TRUE(checked(frontend.switch_effect_config("independent")));
        EXPECT_FALSE(checked(loader.load_layer({"bad", "source"}, "broken chain")));
        EXPECT_FALSE(checked(loader.load_layer({"middle"}, "lost producer")));
        EXPECT_TRUE(checked(loader.load_layer({"independent"}, "still available")));
    };
    reload(false);
    mod.write_effect("source.config", VALID);
    checked(root->hot_reload());
    reload(true);
    mod.write_effect("source.config", R"({"frameBuffer":"first","effectShaders":{}})");
    checked(root->hot_reload());
    reload(false);
}

TEST_F(VulkanRendererRegression, AssetTextureAliasesExpireTogetherAndReloadBeforeCleanup) {
    TileTestAssets assets;
    assets.write_png(logger, "sprite.png", Image::filled({4, 4}, Vec4B::filled(255)));
    assets.write_asset("sprite.frames", R"({
        "frameList":{"target":[0,0,4,4]}, "aliases":{"alias":"target"}
    })");
    auto root = assets.open_root();
    AssetTextureGroup group(*root, checked(renderer->create_texture_group()));
    EXPECT_EQ(checked(group.texture_timeout()), 600000);
    AssetPath target("/sprite.png:target");
    AssetPath alias("/sprite.png:alias");
    auto first = checked(group.load_texture(target));
    EXPECT_EQ(checked(group.load_texture(alias)), first);
    EXPECT_EQ(checked(group.try_texture(alias)), first);
    EXPECT_FALSE(group.cleanup(600000));
    EXPECT_EQ(checked(group.load_texture(target)), first);

    // A submitted draw can still own the old texture after the last path expires.
    EXPECT_FALSE(group.cleanup(0));
    auto second = checked(group.load_texture(alias));
    EXPECT_NE(second, first);
    EXPECT_EQ(checked(group.load_texture(target)), second);

    assets.write_asset("sprite.frames", R"({
        "frameList":{"target":[0,0,2,3]}, "aliases":{"alias":"target"}
    })");
    auto const revision = group.revision();
    {
        auto binding = root->content().pin();
        checked(root->hot_reload());
        EXPECT_EQ(group.revision(), revision);
        EXPECT_FALSE(group.cleanup(600000));
        EXPECT_EQ(checked(group.load_texture(target)), second);
    }
    EXPECT_NE(group.revision(), revision);
    auto replacement = checked(group.load_texture(target));
    EXPECT_EQ(replacement->size(), Vec2U(2, 3));
    EXPECT_EQ(second->size(), Vec2U(4, 4));
    EXPECT_TRUE(group.cleanup(600000));
    EXPECT_FALSE(group.cleanup(600000));
    EXPECT_EQ(checked(group.load_texture(alias)), replacement);
    EXPECT_FALSE(group.cleanup(-1));
    EXPECT_NE(checked(group.load_texture(target)), replacement);

    assets.write_asset("rendering.config", R"({"textureTimeout":false})");
    checked(root->hot_reload());
    EXPECT_FALSE(group.texture_timeout());
    EXPECT_FALSE(group.texture_timeout());
    assets.write_asset("rendering.config", R"({"textureTimeout":0})");
    checked(root->hot_reload());
    EXPECT_EQ(checked(group.texture_timeout()), 0);
}

TEST_F(VulkanRendererRegression, AssetTextureHitsReportOnlyTheFailedLocator) {
    TileTestAssets assets;
    assets.write_png(logger, "base.png", Image::filled({4, 4}, Vec4B::filled(255)));
    // A generated image, unlike a decoded file, supplies the same Image to both paths.
    assets.write_asset("_metadata", R"({"scripts":{"onLoad":["/setup.lua"]}})");
    assets.write_asset("setup.lua", R"(assets.add("/fallback.png", assets.image("/base.png")))");
    auto root = assets.open_root();
    root->settings().assetsSettings.missingImage = "/fallback.png";
    root->logger().remove_stdout_sink();
    AssetTextureGroup group(*root, checked(renderer->create_texture_group()));
    struct Requests : LogSink {
        std::string messages;
        std::optional<std::reference_wrapper<AssetTextureGroup>> evict;

        std::expected<void, StarException> log(std::string_view message, LogLevel) override {
            messages.append(message);
            if (evict && message.contains("Additional requester")) {
                evict->get().cleanup(0);
                evict.reset();
            }
            return {};
        }
    };
    auto requests = std::make_shared<Requests>();
    requests->set_level(LogLevel::Error);
    root->logger().add_sink(requests);
    auto& log = requests->messages;
    AssetPath missing("/missing.png");
    missing.render.type = "player";
    missing.render.id = 51;
    missing.render.master = false;
    auto first = checked(group.load_texture(missing));
    ASSERT_TRUE(first);
    EXPECT_TRUE(log.contains("Render entity: player #51 (Slave)")) << log;
    EXPECT_FALSE(log.contains("Additional requester"));
    log.clear();

    AssetPath good("/fallback.png");
    EXPECT_EQ(checked(group.load_texture(good)), first);
    good.render = missing.render;
    good.render.id = 53;
    EXPECT_EQ(checked(group.try_texture(good)), first);
    EXPECT_EQ(checked(group.load_texture(missing)), first);
    EXPECT_TRUE(log.empty()) << log;

    missing.render.id = 52;
    EXPECT_EQ(checked(group.try_texture(missing)), first);
    EXPECT_TRUE(log.contains("Additional requester")) << log;
    EXPECT_TRUE(log.contains("/missing.png"));
    EXPECT_TRUE(log.contains("Render entity: player #52 (Slave)"));
    EXPECT_FALSE(log.contains("player #51"));
    log.clear();
    EXPECT_EQ(checked(group.try_texture(missing)), first);
    EXPECT_EQ(checked(group.load_texture(missing)), first);
    EXPECT_EQ(checked(group.load_texture(good)), first);
    EXPECT_TRUE(log.empty()) << log;

    // Delivery can retire the texture cache before the caller receives its texture.
    requests->evict = std::ref(group);
    missing.render.id = 53;
    EXPECT_EQ(checked(group.load_texture(missing)), first);
    EXPECT_TRUE(log.contains("Render entity: player #53 (Slave)")) << log;
    EXPECT_FALSE(requests->evict);
    EXPECT_NE(checked(group.load_texture(good)), first);
}

TEST_F(VulkanRendererRegression, TextureBudgetCountsAliasesAndKeepsSubmittedPixels) {
    TileTestAssets assets;
    assets.write_png(logger, "sprite.png", Image::filled({4, 4}, {255, 0, 0, 255}));
    assets.write_asset("sprite.frames", R"({
        "frameList":{"target":[0,0,4,4]}, "aliases":{"alias":"target"}
    })");
    assets.write_png(logger, "other.png", Image::filled({4, 4}, {0, 255, 0, 255}));
    ResourceBudget budget;
    budget.textureBytes = 4 * 4 * 4;
    budget.atlasBytes = 16 * 16 * 4;  // One occupied cell, even for a 4x4 sprite.
    auto root = assets.open_root(budget);
    auto ledger = root->resource_ledger();
    checked(renderer->set_resource_budget(root->resource_budget(), ledger));
    AssetTextureGroup group(*root, checked(renderer->create_texture_group()));
    AssetPath target("/sprite.png:target");
    AssetPath alias("/sprite.png:alias");
    AssetPath other("/other.png");
    checked(renderer->start_frame());
    auto first = checked(group.load_texture(target));
    EXPECT_EQ(first, checked(group.load_texture(alias)));
    EXPECT_EQ(ledger->usage().textureBytes, budget.textureBytes);
    EXPECT_EQ(ledger->usage().atlasBytes, budget.atlasBytes);
    auto second = checked(group.load_texture(other));
    EXPECT_EQ(ledger->usage().textureBytes, 2 * budget.textureBytes);
    EXPECT_EQ(ledger->usage().atlasBytes, budget.atlasBytes);
    EXPECT_EQ(checked(group.load_texture(alias)), first);
    renderer->render(RenderQuad(first, RectF(0, 0, 8, 8)));
    renderer->render(RenderQuad(second, RectF(8, 0, 16, 8)));
    EXPECT_FALSE(group.cleanup(600000));
    EXPECT_EQ(ledger->usage().textureBytes, budget.textureBytes);
    EXPECT_EQ(ledger->usage().evictions, 1u);
    EXPECT_EQ(checked(group.load_texture(alias)), first);
    EXPECT_NE(checked(group.load_texture(other)), second);
    {
        AssetTextureGroup neighbor(*root, checked(renderer->create_texture_group()));
        auto independent = checked(neighbor.load_texture(other));
        EXPECT_NE(independent, second);
        EXPECT_FALSE(group.cleanup(600000));
        EXPECT_EQ(ledger->usage().textureBytes, budget.textureBytes);
        EXPECT_EQ(checked(neighbor.load_texture(other)), independent);
    }
    EXPECT_EQ(ledger->usage().textureBytes, 0u);
    first.reset();
    second.reset();
    auto frame = pixels();
    expect_pixel(frame, WIDTH, 4, 4, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 12, 4, {0, 255, 0, 255});
    EXPECT_EQ(ledger->usage().atlasBytes, budget.atlasBytes);
    for (unsigned i = 0; i < 2; ++i) {
        checked(renderer->start_frame());
        static_cast<void>(pixels());
    }
    // The still-live group needs no idle page after the final frame pin retires.
    EXPECT_EQ(ledger->usage().atlasBytes, 0u);
}

TEST_F(VulkanRendererRegression, ThreadedUploadsRetainOnlyImmutablePixelsUntilRetirement) {
    TileTestAssets assets;
    assets.write_png(logger, "sprite.png", Image::filled({4, 4}, {255, 0, 0, 255}));
    auto root = assets.open_root();
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    std::weak_ptr<Image const> original;
    checked(threaded.start_frame());
    {
        auto group = checked(threaded.create_texture_group());
        AssetTextureGroup cache(*root, group);
        original = checked(checked(root->assets())->image("/sprite.png"));
        auto red = checked(cache.load_texture(AssetPath("/sprite.png")));
        threaded.render(RenderQuad(red, RectF(0, 0, 8, 8)));
        auto bitmap = Image::filled({4, 4}, {0, 255, 0, 255});
        auto green = checked(group->create(bitmap));
        bitmap = Image::filled({4, 4}, {0, 0, 255, 255});
        auto blue = checked(group->create_owned(std::move(bitmap)));
        threaded.render(RenderQuad(green, RectF(8, 0, 16, 8)));
        threaded.render(RenderQuad(blue, RectF(16, 0, 24, 8)));
        cache.cleanup(0);
    }
    checked(threaded.finish_frame());
    auto ticket = threaded.frame_ticket();
    assets.write_png(logger, "sprite.png", Image::filled({4, 4}, {255, 255, 255, 255}));
    checked(root->hot_reload());
    EXPECT_FALSE(original.expired());
    checked(threaded.consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded.retire(ticket));
    EXPECT_TRUE(original.expired());
    expect_pixel(frame, WIDTH, 4, 4, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 12, 4, {0, 255, 0, 255});
    expect_pixel(frame, WIDTH, 20, 4, {0, 0, 255, 255});
    checked(threaded.release_resources());
}

TEST_F(VulkanRendererRegression, ThreadedGlyphBudgetEvictsColdGlyphsBeforeCommandConsumption) {
    TileTestAssets assets;
    auto library = checked(FontLibrary::create());
    auto face =
        checked(Font::load(library, String(STAR_BUNDLED_FONTS "/font/spacemono/spacemono.woff2")));
    checked(face->set_pixel_size(24));
    ResourceBudget budget;
    budget.glyphBytes = texture_payload_bytes(checked(face->render(U'A')).image);
    budget.atlasBytes = 32 * 32 * 4;
    auto root = assets.open_root(budget);
    auto ledger = root->resource_ledger();
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    auto configured = std::async(std::launch::async, [&] {
        return threaded.set_resource_budget(root->resource_budget(), ledger);
    });
    while (configured.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        dispatcher.drain();
        std::this_thread::yield();
    }
    checked(configured.get());

    checked(threaded.start_frame());
    {
        FontTextureGroup group(*root, checked(threaded.create_texture_group()));
        FontTextureGroup::FontSet fonts;
        checked(fonts.insert_or_assign("mono", face));
        checked(group.replace_fonts(std::move(fonts), "mono", "", ""));
        auto glyph = [&](char32_t c) { return checked(group.glyph_texture(c, 24)).get().texture; };
        auto a = glyph(U'A');
        auto b = glyph(U'B');
        EXPECT_GT(ledger->usage().glyphBytes, budget.glyphBytes);
        EXPECT_EQ(a, glyph(U'A'));
        group.cleanup(600000);
        EXPECT_EQ(ledger->usage().glyphBytes, budget.glyphBytes);
        EXPECT_EQ(a, glyph(U'A'));
        EXPECT_NE(b, glyph(U'B'));
        threaded.render(RenderQuad(a, Vec2F(8, 8)));
        threaded.render(RenderQuad(b, Vec2F(56, 8)));
    }
    EXPECT_EQ(ledger->usage().glyphBytes, 0u);
    checked(threaded.finish_frame());
    auto ticket = threaded.frame_ticket();
    checked(threaded.consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded.retire(ticket));
    EXPECT_EQ(ledger->usage().atlasBytes, budget.atlasBytes);
    for (auto left : {0u, WIDTH / 2}) {
        bool visible = false;
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = left; x < left + WIDTH / 2; ++x)
                visible |= frame[y * WIDTH + x][0] != 0;
        EXPECT_TRUE(visible);
    }
    checked(threaded.release_resources());
}

TEST_F(VulkanRendererRegression, FenceRetirementIsBoundedAndShutdownDrainsBacklog) {
    auto ledger = std::make_shared<ResourceLedger>();
    ResourceBudget budget;
    budget.retirePerFrame = 1;
    budget.textureBytes = 0;
    checked(renderer->set_resource_budget(budget, ledger));
    checked(renderer->start_frame());
    auto image = Image::filled({2, 2}, {255, 0, 0, 255});
    for (unsigned i = 0; i != 4; ++i)
        renderer->render(RenderQuad(checked(renderer->create_texture(image)), Vec2F(4 * i, 0)));
    auto before = ledger->usage();
    EXPECT_EQ(before.textureBytes, 4 * image.size_bytes());
    auto present = [&] {
        checked(renderer->finish_frame());
        ImDrawData empty;
        EXPECT_TRUE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    };
    present();
    // Submitting and preparing the other slot do not retire the first slot's pins.
    checked(renderer->start_frame());
    EXPECT_EQ(ledger->usage().textureBytes, before.textureBytes);
    EXPECT_EQ(ledger->usage().pendingRetirements, 0u);
    present();
    auto baseline = ledger->usage().retired;
    for (unsigned retired = 1; retired <= 2; ++retired) {
        checked(renderer->start_frame());
        auto usage = ledger->usage();
        EXPECT_EQ(usage.retired, baseline + retired);
        EXPECT_EQ(usage.pendingRetirements, 4 - retired);
        EXPECT_EQ(usage.textureBytes, (4 - retired) * image.size_bytes());
        present();
    }
    auto external = checked(renderer->create_texture(image));
    renderer.reset();
    EXPECT_EQ(ledger->usage().pendingRetirements, 0u);
    EXPECT_EQ(ledger->usage().textureBytes, image.size_bytes());
    EXPECT_NE(vk.device, VK_NULL_HANDLE);
    external.reset();
    EXPECT_EQ(ledger->usage().textureBytes, 0u);
    EXPECT_EQ(vk.device, VK_NULL_HANDLE);
}

}  // namespace
