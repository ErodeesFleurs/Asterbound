import std;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.directives;
import star.json;
import star.list;
import star.parallax;
import star.particle;
import star.string;
import star.vector;
import star.weather_types;

#include "gtest/gtest.h"

using namespace Star;

TEST(WeatherTest, LegacyTypeWireIsAtomicAndKeepsLocalParallax) {
    WeatherType source;
    source.name = "transmitted";
    Particle particle;
    particle.type = Particle::Type::Text;
    particle.string = "sleet";
    particle.size = particle.baseSize = 3;
    source.particles = {{particle, 0.625f, true}};
    source.projectiles = {{"grenade", JsonObject{{"power", 9}}, {2, -3}, 1.25f, 7, 2, 0.5f}};
    source.maximumWind = 4.25f;
    source.duration = {12, 19};
    source.weatherNoises = {"thunder"};
    source.statusEffects = {"shock", "wet"};
    source.parallax = "/transmitted.parallax";

    // Assemble the legacy record independently of WeatherType's stream operators.
    DataStreamBuffer wire;
    ASSERT_TRUE(wire << String("transmitted"));
    ASSERT_TRUE(wire.write_vlq_u(1));
    ASSERT_TRUE(wire << particle << 0.625f << true);
    ASSERT_TRUE(wire.write_vlq_u(1));
    ASSERT_TRUE(wire << String("grenade") << Json(JsonObject{{"power", 9}}) << 2.0f << -3.0f
                     << 1.25f << 7 << 2 << 0.5f);
    ASSERT_TRUE(wire << 4.25f << 12.0f << 19.0f);
    ASSERT_TRUE(wire.write_vlq_u(1));
    ASSERT_TRUE(wire << String("thunder"));
    ASSERT_TRUE(wire.write_vlq_u(2));
    ASSERT_TRUE(wire << String("shock") << String("wet"));
    auto bytes = wire.take_data();
    auto encoded = DataStreamBuffer::serialize(source);
    ASSERT_TRUE(encoded) << encoded.error().what();
    EXPECT_EQ(*encoded, bytes);

    WeatherType destination = source;
    destination.name = "retained";
    destination.particles.front().particle.string = "rain";
    destination.particles.front().particle.baseSize = 9;
    destination.particles.front().density = 2;
    destination.particles.front().autoRotate = false;
    destination.projectiles = {{"old", Json(), {-4, 5}, 0.25f, 3, 1, -0.5f}};
    destination.maximumWind = 1;
    destination.duration = {3, 5};
    destination.weatherNoises = {"rain"};
    destination.statusEffects = {"oldEffect"};
    destination.parallax = "/local.parallax";
    auto retained = destination.to_json();
    ASSERT_TRUE(retained);
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        SCOPED_TRACE(n);
        ASSERT_FALSE(DataStreamBuffer::deserialize(destination, bytes.span().first(n)));
        auto afterFailure = destination.to_json();
        ASSERT_TRUE(afterFailure) << afterFailure.error().what();
        ASSERT_EQ(*afterFailure, *retained);
        EXPECT_EQ(destination.particles.front().particle.baseSize, 9);
    }

    ASSERT_TRUE(DataStreamBuffer::deserialize(destination, bytes.span()));
    source.parallax = "/local.parallax";
    auto restored = destination.to_json();
    auto expected = source.to_json();
    ASSERT_TRUE(restored) << restored.error().what();
    ASSERT_TRUE(expected) << expected.error().what();
    ASSERT_EQ(*restored, *expected);
    EXPECT_EQ(destination.particles.front().particle.baseSize, particle.size);
}

TEST(ParallaxTest, WindSettingsRoundTrip) {
    for (bool enabled : {false, true}) {
        SCOPED_TRACE(enabled);
        ParallaxLayer layer;
        if (enabled) {
            layer.followsWind = true;
            layer.windSpeedMultiplier = 0.25f;
        }
        auto restored = ParallaxLayer::create(layer.store());
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(restored->followsWind, enabled);
        EXPECT_EQ(restored->windSpeedMultiplier, enabled ? std::optional{0.25f} : std::nullopt);
    }
}

TEST(ParallaxTest, JsonNumericBounds) {
    ParallaxLayer layer;
    layer.textures = {"/legacy.png"};
    layer.parallaxValue = {-2.0f, 3.0f};
    layer.speed = {4.0f, -1.5f};
    layer.frameNumber = 3;
    layer.frameOffset = -1;
    layer.animationCycle = 3.0f;
    layer.alpha = 0.125f;
    auto store = layer.store();
    EXPECT_EQ(store.contains("alpha"), false);

    auto restored = ParallaxLayer::create(store);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored->store(), store);
    EXPECT_EQ(restored->alpha, 1.0f);
    EXPECT_EQ(restored->animation_frame(-0.5), 2u);
    EXPECT_EQ(restored->animation_frame(0.0), 2u);
    EXPECT_EQ(restored->animation_frame(1.0), 0u);
    EXPECT_EQ(restored->animation_frame(2.0), 1u);
    EXPECT_EQ(restored->animation_frame(3.0), 2u);
    EXPECT_EQ(restored->animation_frame(1.0e300),
              restored->animation_frame(std::fmod(1.0e300, 3.0)));
    restored->frameOffset = std::numeric_limits<int>::min();
    EXPECT_EQ(restored->animation_frame(0.0), 1u);
    restored->frameOffset = std::numeric_limits<int>::max();
    EXPECT_EQ(restored->animation_frame(2.0), 0u);

    auto legacyZero = store.set("frameNumber", 0);
    ASSERT_TRUE(legacyZero);
    auto staticLayer = ParallaxLayer::create(*legacyZero);
    ASSERT_TRUE(staticLayer);
    EXPECT_EQ(staticLayer->store(), *legacyZero);
    EXPECT_EQ(staticLayer->animation_frame(1.0), 0u);

    auto beyondInt = std::int64_t(std::numeric_limits<int>::max()) + 1;
    std::initializer_list<std::pair<String, Json>> invalid{{"frameNumber", -1},
                                                           {"frameNumber", beyondInt},
                                                           {"frameOffset", beyondInt},
                                                           {"animationCycle", 0},
                                                           {"animationCycle", -1},
                                                           {"animationCycle", 0x1p-149},
                                                           {"animationCycle", 1e39},
                                                           {"parallaxValue", JsonArray{0, 1}},
                                                           {"parallaxValue",
                                                            JsonArray{1, 1e39}},
                                                           {"zLevel", 1e39},
                                                           {"verticalOrigin", 1e39},
                                                           {"parallaxOffset",
                                                            JsonArray{0, 1e39}},
                                                           {"speedY", 1e39},
                                                           {"tileLimitTop", 1e39},
                                                           {"windSpeedMultiplier", 1e39}};
    for (auto const& [key, value] : invalid) {
        auto malformed = store.set(key, value);
        ASSERT_TRUE(malformed);
        auto loaded = ParallaxLayer::create(*malformed);
        ASSERT_FALSE(loaded) << key.utf8();
    }
}

TEST(ParallaxTest, LegacyLayerWireIsAtomic) {
    // Big-endian legacy bytes: includes alpha, but not frame count, offset, or cycle.
    static constexpr char WIRE[] =
        "\x02\x04"
        "base"
        "\x03"
        "mod"
        "\x06"
        "?flipx"
        "\x3f\x00\x00\x00\x40\x00\x00\x00\xc0\x80\x00\x00"
        "\x01\x00\x01\x40\xf0\x00\x00\x00"
        "\x41\x40\x00\x00\xc0\x00\x00\x00\x40\x40\x00\x00\xbe\x80\x00\x00"
        "\x03"
        "day"
        "\x40\xc8\x00\x00\xbf\x80\x00\x00"
        "\x01\x01\x3e\x80\x00\x00\x01\x00\x3e\x00\x00\x00";
    auto bytes = std::span(WIRE).first(sizeof(WIRE) - 1);
    ParallaxLayer expected;
    expected.textures = {"base", "mod"};
    expected.directives = String("?flipx");
    expected.alpha = 0.5f;
    expected.parallaxValue = {2, -4};
    expected.repeat = {1, 0};
    expected.tileLimitTop = 7.5f;
    expected.verticalOrigin = 12;
    expected.zLevel = -2;
    expected.parallaxOffset = {3, -0.25f};
    expected.timeOfDayCorrelation = "day";
    expected.speed = {6.25f, -1};
    expected.followsWind = true;
    expected.windSpeedMultiplier = 0.25f;
    expected.unlit = true;
    expected.fadePercent = 0.125f;

    ParallaxLayer destination;
    destination.textures = {"retained"};
    destination.alpha = 0.75f;
    destination.tileLimitBottom = -3.0f;
    destination.frameNumber = 12;
    destination.frameOffset = -20;
    destination.animationCycle = 8.0f;
    auto retained = destination.store();
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        auto decoded = DataStreamBuffer::deserialize(destination, bytes.first(n));
        ASSERT_FALSE(decoded) << n;
        EXPECT_EQ(destination.store(), retained) << n;
        EXPECT_EQ(destination.alpha, 0.75f) << n;
    }
    ASSERT_TRUE(DataStreamBuffer::deserialize(destination, bytes));
    EXPECT_EQ(destination.store(), expected.store());
    EXPECT_EQ(destination.alpha, expected.alpha);

    expected.frameNumber = 7;
    expected.frameOffset = -2;
    expected.animationCycle = 6.0f;
    auto encoded = DataStreamBuffer::serialize(expected);
    ASSERT_TRUE(encoded);
    EXPECT_EQ(*encoded, ByteArray(bytes));
}
