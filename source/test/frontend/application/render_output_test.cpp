import std;
import star.format;
import star.json;
import star.map;
import star.renderer;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

TEST(RendererShaderGuard, AcceptsWindowsAndMixedLineEndings) {
    constexpr std::string_view LF = "#version 140\nvoid main() {\n  gl_Position = vec4(0.0);\n}\n";
    constexpr std::string_view CRLF =
        "#version 140\r\nvoid main() {\r\n  gl_Position = vec4(0.0);\r\n}\r\n";
    constexpr std::string_view MIXED =
        "#version 140\r\nvoid main() {\n  gl_Position = vec4(0.0);\r\n}\n";
    EXPECT_EQ(legacy_shader_source_fingerprint(LF), legacy_shader_source_fingerprint(CRLF));
    EXPECT_EQ(legacy_shader_source_fingerprint(LF), legacy_shader_source_fingerprint(MIXED));
    // Existing LF guards retain the standard FNV-1a-64 encoding.
    EXPECT_EQ(legacy_shader_source_fingerprint("hello"), 0xa430d84680aabd0bull);
}

TEST(RendererShaderGuard, StillDetectsSourceChanges) {
    constexpr std::string_view ORIGINAL = "void main() { gl_Position = vec4(0.0); }\n";
    EXPECT_NE(legacy_shader_source_fingerprint(ORIGINAL),
              legacy_shader_source_fingerprint("void main() { gl_Position = vec4(1.0); }\r\n"));
    EXPECT_NE(legacy_shader_source_fingerprint("a\nb"), legacy_shader_source_fingerprint("ab"));
    EXPECT_NE(legacy_shader_source_fingerprint("a\rb"), legacy_shader_source_fingerprint("ab"));
    EXPECT_NE(legacy_shader_source_fingerprint("a\r"), legacy_shader_source_fingerprint("a"));
    EXPECT_NE(legacy_shader_source_fingerprint("a b"), legacy_shader_source_fingerprint("ab"));
    EXPECT_NE(legacy_shader_source_fingerprint(std::string_view("a\0b", 3)),
              legacy_shader_source_fingerprint("a"));
}

TEST(RenderOutputSettings, InclusiveLimitsAndAdjacentFloats) {
    EXPECT_TRUE(validate_render_output_settings({RenderOutputMode::Hdr10, -10, 80, 80}));
    EXPECT_TRUE(validate_render_output_settings({RenderOutputMode::Hdr10, 10, 500, 10000}));
    EXPECT_TRUE(validate_render_output_settings(
        {RenderOutputMode::Sdr, std::numeric_limits<float>::denorm_min(), 203, 203}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, std::nextafter(-10.0f, -11.0f), 203, 1000}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, std::nextafter(10.0f, 11.0f), 203, 1000}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, 0, std::nextafter(80.0f, 0.0f), 1000}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, 0, std::nextafter(500.0f, 501.0f), 1000}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, 0, 203, std::nextafter(203.0f, 0.0f)}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, 0, 203, std::nextafter(10000.0f, 10001.0f)}));
}

TEST(RenderOutputSettings, RejectsNonfiniteComponents) {
    for (auto member : {&RenderOutputSettings::exposure, &RenderOutputSettings::paperWhiteNits,
                        &RenderOutputSettings::peakNits}) {
        for (auto bits : {0x7fc00001u, 0x7f800000u, 0xff800000u}) {
            RenderOutputSettings settings;
            settings.*member = std::bit_cast<float>(bits);
            EXPECT_FALSE(validate_render_output_settings(settings));
        }
    }
}

TEST(RenderOutputSettings, ConfigurationChecksBeforeFloatNarrowing) {
    auto parse = [](double exposure, double paperWhite, double peak) {
        return render_output_settings_from_json(JsonObject{{"renderOutput", "hdr10"},
                                                           {"renderExposure", exposure},
                                                           {"hdrPaperWhite", paperWhite},
                                                           {"hdrPeakLuminance", peak}});
    };
    EXPECT_TRUE(parse(-10, 80, 80));
    EXPECT_TRUE(parse(10, 500, 10000));
    EXPECT_FALSE(parse(std::nextafter(-10.0, -11.0), 203, 1000));
    EXPECT_FALSE(parse(std::nextafter(10.0, 11.0), 203, 1000));
    EXPECT_FALSE(parse(0, std::nextafter(80.0, 0.0), 1000));
    EXPECT_FALSE(parse(0, std::nextafter(500.0, 501.0), 1000));
    EXPECT_FALSE(parse(0, 203, std::nextafter(203.0, 0.0)));
    EXPECT_FALSE(parse(0, 203, std::nextafter(10000.0, 10001.0)));
}
