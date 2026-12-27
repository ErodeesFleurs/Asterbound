import std;
import star.algorithm;
import star.fixed_scheduler;
import star.format;
import star.list;
import star.map;
import star.string;
import star.json;
import star.renderer;

#include "gtest/gtest.h"

#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

using namespace Star;

TEST(RenderPreferences, RejectsMalformedFieldsIndependentlyAndRemembersThem) {
    RenderPreferences prefs;
    JsonObject config{{"renderOutput", "hdr10"},
                      {"renderExposure", 2},
                      {"hdrPaperWhite", 300},
                      {"hdrPeakLuminance", 800},
                      {"renderFpsLimit", 119.875},
                      {"worldInterpolation", false},
                      {"vsync", false},
                      {"hdr", false}};
    auto initial = prefs.observe(config);
    ASSERT_TRUE(initial && initial->empty());
    RenderOutputSettings expected{RenderOutputMode::Hdr10, 2, 300, 800};
    EXPECT_EQ(prefs.output, expected);
    EXPECT_EQ(prefs.fpsLimit, 119.875);

    config.set("hdrPeakLuminance", 299);
    config.set("renderFpsLimit", std::bit_cast<double>(std::uint64_t{0x7ff8000000000001}));
    config.set("hdr", "no");
    config.set("worldInterpolation", "no");
    config.set("vsync", true);
    Json snapshot(config);
    auto rejected = prefs.observe(snapshot);
    ASSERT_TRUE(rejected);
    EXPECT_EQ(rejected->size(), 4u);
    EXPECT_FALSE(prefs.worldInterpolation);
    EXPECT_EQ(prefs.output, expected);
    EXPECT_EQ(prefs.fpsLimit, 119.875);
    EXPECT_FALSE(prefs.hdr);
    EXPECT_TRUE(prefs.vsync);
    auto unchanged = prefs.observe(snapshot);
    ASSERT_TRUE(unchanged && unchanged->empty());
    config.set("unrelated", true);
    auto unrelated = prefs.observe(config);
    ASSERT_TRUE(unrelated && unrelated->empty());

    config.set("hdrPeakLuminance", 600);
    config.set("renderFpsLimit", 60);
    config.set("hdr", true);
    config.set("vsync", 1);
    config.set("worldInterpolation", true);
    auto corrected = prefs.observe(config);
    ASSERT_TRUE(corrected);
    EXPECT_EQ(corrected->size(), 1u);
    expected.peakNits = 600;
    EXPECT_EQ(prefs.output, expected);
    EXPECT_EQ(prefs.fpsLimit, 60);
    EXPECT_TRUE(prefs.worldInterpolation);
    EXPECT_TRUE(prefs.hdr);
    EXPECT_TRUE(prefs.vsync);
}

TEST(RenderPreferences, OnlyExactZeroIsUnlimitedAtTheFloatSchedulingBoundary) {
    RenderPreferences prefs;
    JsonObject config{{"renderOutput", "legacy"},
                      {"renderExposure", 0},
                      {"hdrPaperWhite", 203},
                      {"hdrPeakLuminance", 1000},
                      {"vsync", false}};
    auto observe = [&](double rate) {
        config.set("renderFpsLimit", rate);
        return prefs.observe(config);
    };
    auto checkSchedule = [&](bool unlimited) {
        auto now =
            std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>{
                std::chrono::seconds(1)};
        FixedScheduler scheduler;
        float const volatile controllerRate = static_cast<float>(prefs.fpsLimit);
        scheduler.set_render_rate(controllerRate, now);
        ASSERT_TRUE(scheduler.begin_render(now));
        EXPECT_EQ(scheduler.begin_render(now), unlimited);
    };
    constexpr double MIN_CAP = std::numeric_limits<float>::min();
    constexpr double CUSTOM_CAP = 59.94;
    auto accepts = [&](double rate, bool unlimited = false) {
        auto accepted = observe(rate);
        ASSERT_TRUE(accepted && accepted->empty());
        EXPECT_EQ(std::bit_cast<std::uint64_t>(prefs.fpsLimit), std::bit_cast<std::uint64_t>(rate));
        checkSchedule(unlimited);
    };
    auto rejects = [&](std::uint64_t bits) {
        volatile auto runtimeBits = bits;
        SCOPED_TRACE(bits);
        auto rejected = observe(std::bit_cast<double>(static_cast<std::uint64_t>(runtimeBits)));
        ASSERT_TRUE(rejected);
        EXPECT_EQ(*rejected, (List<std::string_view>{"renderFpsLimit"}));
        EXPECT_EQ(prefs.fpsLimit, CUSTOM_CAP);
        checkSchedule(false);
    };

    accepts(0.0, true);
    accepts(-0.0, true);
    accepts(MIN_CAP);
    accepts(CUSTOM_CAP);
    constexpr double FLOAT_SUBNORMAL = std::numeric_limits<float>::denorm_min();
    rejects(1);                      // Smallest positive binary64.
    rejects(0x8000000000000001ull);  // DAZ must not accept it as signed zero.
    rejects(std::bit_cast<std::uint64_t>(FLOAT_SUBNORMAL / 4));

#if defined(__SSE__) || defined(_M_X64)
    auto floatingMode = _mm_getcsr();
    auto restoreMode = make_scope_exit([floatingMode] { _mm_setcsr(floatingMode); });
    constexpr unsigned DAZ = 0x0040, FTZ = 0x8000;
    constexpr auto MIN_CAP_BITS = std::bit_cast<std::uint64_t>(MIN_CAP);
    for (auto flush : {0u, DAZ, FTZ, DAZ | FTZ}) {
        SCOPED_TRACE(flush);
        _mm_setcsr((floatingMode & ~(DAZ | FTZ)) | flush);
        accepts(std::bit_cast<double>(MIN_CAP_BITS - 1));  // Rounds up to normal.
        accepts(MIN_CAP);
        if (!flush) {
            accepts(FLOAT_SUBNORMAL);
            accepts(CUSTOM_CAP);
        } else {
            accepts(CUSTOM_CAP);
            rejects(std::bit_cast<std::uint64_t>(FLOAT_SUBNORMAL));
            rejects(1);
            rejects(0x8000000000000001ull);
        }
        // Recover from rejection and make sure exact zero still uncaps.
        accepts(0.0, true);
    }
#endif
}

TEST(RenderPreferences, InvalidColdConfigurationUsesDefaultsWithoutMaskingInvalidRoot) {
    RenderPreferences prefs;
    Json config(JsonObject{{"renderOutput", "unsupported"},
                           {"renderFpsLimit", -1},
                           {"vsync", JsonArray{}},
                           {"hdr", 1}});
    auto result = prefs.observe(config);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->size(), 4u);
    EXPECT_EQ(prefs.output, RenderOutputSettings{});
    EXPECT_EQ(prefs.fpsLimit, 0);
    EXPECT_TRUE(prefs.vsync);
    EXPECT_TRUE(prefs.hdr);
    EXPECT_FALSE(prefs.observe(JsonArray{}));
}

TEST(RenderPreferences, DisplayAndCameraFieldsKeepIndependentLastGoodValues) {
    RenderPreferences prefs;
    JsonObject fields{{"renderOutput", "legacy"},
                      {"renderExposure", 0},
                      {"hdrPaperWhite", 203},
                      {"hdrPeakLuminance", 1000},
                      {"vsync", true},
                      {"renderFpsLimit", 0},
                      {"antiAliasing", true},
                      {"limitTextureAtlasSize", true},
                      {"useMultiTexturing", false},
                      {"interfaceScale", 1.5},
                      {"zoomLevel", 2.75},
                      {"cameraSpeedFactor", 0.5}};
    auto initial = prefs.observe(fields);
    ASSERT_TRUE(initial && initial->empty());
    fields.set("limitTextureAtlasSize", JsonObject{});
    fields.set("useMultiTexturing", "true");
    fields.set("antiAliasing", 0);
    fields.set("interfaceScale", -0.5);
    fields.set("zoomLevel", std::numeric_limits<double>::max());
    fields.set("cameraSpeedFactor", 0);
    fields.set("hardwareCursor", false);
    auto rejected = prefs.observe(fields);
    ASSERT_TRUE(rejected);
    EXPECT_EQ(rejected->size(), 6u);
    EXPECT_TRUE(prefs.antiAliasing);
    EXPECT_TRUE(prefs.limitTextureAtlasSize);
    EXPECT_FALSE(prefs.useMultiTexturing);
    EXPECT_FALSE(prefs.hardwareCursor);
    EXPECT_EQ(prefs.interfaceScale, 1.5f);
    EXPECT_EQ(prefs.zoomLevel, 2.75f);
    EXPECT_EQ(prefs.cameraSpeedFactor, 0.5f);
    fields.set("interfaceScale", 0);
    fields.set("zoomLevel", 4);
    auto corrected = prefs.observe(fields);
    ASSERT_TRUE(corrected && corrected->empty());
    EXPECT_EQ(prefs.interfaceScale, 0);
    EXPECT_EQ(prefs.zoomLevel, 4);
}
