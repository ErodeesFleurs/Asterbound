import std;
import star.algorithm;
import star.cellular_light_array;
import star.cellular_lighting;
import star.format;
import star.game_types;
import star.image;
import star.json;
import star.light_source;
import star.rect;
import star.simulation_batches;
import star.string;
import star.test_lighting;
import star.tile_sector_array;
import star.vector;
import star.worker_pool;
import star.world_client;
import star.world_geometry;
import star.world_render_data;

#include "gtest/gtest.h"

using namespace Star;

namespace {

template <typename T>
concept has_lightmap_span = requires(T&& map) { std::forward<T>(map).span(); };

static_assert(std::same_as<decltype(std::declval<Lightmap&>().span()), std::span<float>>);
static_assert(
    std::same_as<decltype(std::declval<Lightmap const&>().span()), std::span<float const>>);
static_assert(!has_lightmap_span<Lightmap> && !has_lightmap_span<Lightmap const>);
static_assert(std::is_convertible_v<Lightmap&, ImageView> &&
              std::is_convertible_v<Lightmap const&, ImageView>);
static_assert(!std::is_convertible_v<Lightmap&&, ImageView> &&
              !std::is_convertible_v<Lightmap const&&, ImageView>);

template <light_traits Traits>
void check_point_obstacle_snapshot_refresh(bool asSpread) {
    using Array = CellularLightArray<Traits>;
    typename Traits::Value value;
    if constexpr (std::same_as<Traits, ScalarLightTraits>)
        value = 1.0f;
    else
        value = Vec3F(1.0f, 0.8f, 0.6f);
    Array reused;
    Array reference;
    auto parameters = LightParameters::create(0, 32, 1, 32, 1, 0, false);
    ASSERT_TRUE(parameters);
    for (Array& array : {std::ref(reused), std::ref(reference)}) {
        array.set_parameters(*parameters);
        ASSERT_TRUE(array.begin(20, 20));
        array.add_point_light({{4.5f, 10.5f}, value, 0, 0, 0, asSpread});
    }
    auto& retainedCell = reused.cell(10, 10);
    // The obstacle is outside the query, but inside rays cast into it.
    reused.calculate(11, 1, 19, 19);
    auto unobstructed = Traits::max_intensity(reused.get_light(15, 10));
    ASSERT_GT(unobstructed, 0.0f);
    for (bool obstacle : {true, false, true}) {
        for (std::size_t i = 0; i < 400; ++i) {
            reused.cell_at_index(i).light = {};
            reference.cell_at_index(i).light = {};
        }
        // Mutate through a reference obtained before the previous calculation,
        // bypassing set_obstacle. A cache updated only by setters would be stale.
        retainedCell.obstacle = obstacle;
        reference.set_obstacle(10, 10, obstacle);
        reused.calculate(11, 1, 19, 19);
        reference.calculate(11, 1, 19, 19);
        using Bits = std::array<std::byte, sizeof(typename Traits::Value)>;
        for (std::size_t i = 0; i < 400; ++i)
            EXPECT_EQ(std::bit_cast<Bits>(reused.cell_at_index(i).light),
                      std::bit_cast<Bits>(reference.cell_at_index(i).light));
        auto brightness = Traits::max_intensity(reused.get_light(15, 10));
        if (obstacle)
            EXPECT_LT(brightness, unobstructed);
        else
            EXPECT_EQ(brightness, unobstructed);
    }
    ASSERT_TRUE(reused.begin(8, 12));
    reused.add_point_light({{2.5f, 4.5f}, value, 0, 0, 0, asSpread});
    reused.cell_at_index(3 * 12 + 5).obstacle = true;
    reused.calculate(1, 1, 7, 11);
    // The horizontal ray misses (3,5), while the ray to (6,5) crosses it
    // with weight 1/4. Distance alone differs by less than 0.01 here, so an
    // old 20-cell column stride cannot satisfy this attenuation difference.
    EXPECT_GT(Traits::max_intensity(reused.get_light(6, 4)) -
                  Traits::max_intensity(reused.get_light(6, 5)),
              0.1f);
}

template <light_traits Traits>
void check_point_ray_orientations() {
    typename Traits::Value value;
    if constexpr (std::same_as<Traits, ScalarLightTraits>)
        value = 1.0f;
    else
        value = Vec3F(1.0f, 0.8f, 0.6f);
    for (auto [obstacle, obstacleRange] :
         {std::pair{false, 2.0f}, std::pair{true, 2.0f}, std::pair{true, 0.25f}}) {
        CellularLightArray<Traits> array;
        auto parameters = LightParameters::create(0, 20, 1, 20, obstacleRange, 0, false);
        ASSERT_TRUE(parameters);
        array.set_parameters(*parameters);
        ASSERT_TRUE(array.begin(24, 24));
        array.add_point_light({{10.5f, 10.5f}, value, 0, 0, 0, false});
        array.set_obstacle(10, 10, obstacle);
        array.calculate(1, 1, 23, 23);
        for (auto target :
             {Vec2I(15, 10), Vec2I(5, 10), Vec2I(10, 15), Vec2I(10, 5), Vec2I(15, 15), Vec2I(5, 5),
              Vec2I(5, 15), Vec2I(15, 5), Vec2I(17, 12), Vec2I(3, 8), Vec2I(12, 17), Vec2I(8, 3)}) {
            auto delta = Vec2F(target - Vec2I(10, 10));
            float distance = delta.magnitude();
            float expected = 1.0f - distance / 20.0f;
            if (obstacle) {
                // An isolated source-center obstacle covers exactly half a ray cell.
                // Circularization scales that half by the dominant direction axis.
                float dominant =
                    std::max(std::fabs(delta[0] / distance), std::fabs(delta[1] / distance));
                expected -= 0.5f / obstacleRange / dominant;
            }
            expected = std::max(expected, 0.0f);
            EXPECT_NEAR(Traits::max_intensity(array.get_light(target[0], target[1])), expected,
                        0.000001f)
                << target[0] << "," << target[1] << " obstacle=" << obstacle
                << " range=" << obstacleRange;
        }
    }
    for (bool vertical : {false, true}) {
        CellularLightArray<Traits> array;
        auto parameters = LightParameters::create(0, 20, 1, 20, 2, 0, false);
        ASSERT_TRUE(parameters);
        array.set_parameters(*parameters);
        ASSERT_TRUE(array.begin(24, 24));
        array.add_point_light(
            {vertical ? Vec2F(10.5f, 10.0f) : Vec2F(10.0f, 10.5f), value, 0, 0, 0, false});
        array.set_obstacle(10, 10, true);
        array.set_obstacle(vertical ? 10 : 9, vertical ? 9 : 10, true);
        array.calculate(1, 1, 23, 23);
        // Corrected source coordinates are 9.5, an endpoint-rounding tie.
        // Both directions cross one full obstacle cell at distance 5.5.
        for (int coordinate : {4, 15})
            EXPECT_NEAR(Traits::max_intensity(array.get_light(vertical ? 10 : coordinate,
                                                              vertical ? coordinate : 10)),
                        0.225f, 0.000001f);
    }
}

template <light_traits Traits>
void check_nonfinite_point_sources() {
    using Array = CellularLightArray<Traits>;
    using Value = typename Array::LightValue;
    Value value;
    if constexpr (std::same_as<Traits, ScalarLightTraits>)
        value = 0.875f;
    else
        value = Vec3F(0.875f, 0.625f, 0.25f);

    for (bool additive : {false, true}) {
        auto parameters = LightParameters::create(0, 16, 2, 20, 2, 0, additive);
        ASSERT_TRUE(parameters);
        for (bool asSpread : {false, true}) {
            Array expected;
            Array actual;
            typename Array::PointLight valid{{7.5f, 7.5f}, value, 1.0f, 0.25f, 0.5f, asSpread};
            for (Array& array : {std::ref(expected), std::ref(actual)}) {
                array.set_parameters(*parameters);
                ASSERT_TRUE(array.begin(16, 16));
                array.add_point_light(valid);
            }

            for (auto bits : {0x7fc00001u, 0x7f800000u, 0xff800000u}) {
                volatile std::uint32_t input = bits;  // Preserve the payload under fast math.
                float invalid = std::bit_cast<float>(static_cast<std::uint32_t>(input));
                for (std::size_t axis = 0; axis < 2; ++axis) {
                    auto source = valid;
                    source.position[axis] = invalid;
                    actual.add_point_light(source);
                }
                if constexpr (std::same_as<Traits, ScalarLightTraits>) {
                    auto source = valid;
                    source.value = invalid;
                    actual.add_point_light(source);
                } else {
                    for (std::size_t channel = 0; channel < 3; ++channel) {
                        auto source = valid;
                        source.value[channel] = invalid;
                        actual.add_point_light(source);
                    }
                }
                for (auto field : {&Array::PointLight::beam, &Array::PointLight::beamAngle,
                                   &Array::PointLight::beamAmbience}) {
                    auto source = valid;
                    source.*field = invalid;
                    actual.add_point_light(source);
                }

                auto unlitBeam = valid;
                unlitBeam.position = Vec2F(3.25f, 4.75f);
                unlitBeam.beam = 0.0f;
                expected.add_point_light(unlitBeam);
                unlitBeam.beamAngle = invalid;
                unlitBeam.beamAmbience = invalid;
                actual.add_point_light(unlitBeam);
            }

            expected.calculate(0, 0, 16, 16);
            actual.calculate(0, 0, 16, 16);
            using Bits = std::array<std::byte, sizeof(Value)>;
            for (std::size_t i = 0; i < 256; ++i)
                EXPECT_EQ(std::bit_cast<Bits>(actual.cell_at_index(i).light),
                          std::bit_cast<Bits>(expected.cell_at_index(i).light));
        }
    }
}

template <light_traits Traits>
void check_point_hdr() {
    CellularLightArray<Traits> array;
    typename Traits::Value value;
    if constexpr (std::same_as<Traits, ScalarLightTraits>)
        value = 0x1p126f;
    else
        value = Vec3F(0x1p126f, 0x1p125f, 0x1p124f);
    for (bool additive : {false, true}) {
        auto parameters = LightParameters::create(0, 8, 2, 16, 2, 0, additive);
        ASSERT_TRUE(parameters);
        array.set_parameters(*parameters);
        for (bool asSpread : {false, true}) {
            ASSERT_TRUE(array.begin(8, 8));
            array.add_point_light({{3.5f, 3.5f}, value, 0, 0, 0, asSpread});
            array.calculate(2, 2, 5, 5);
            EXPECT_EQ(array.get_light(3, 3), value);
            EXPECT_EQ(array.get_light(3, 4), additive && asSpread ? value * 0.15f : value);
        }
    }
}

TEST(CellularLightArray, PointObstacleSnapshotRefreshesMutableCellsAndStride) {
    for (bool asSpread : {false, true}) {
        check_point_obstacle_snapshot_refresh<ScalarLightTraits>(asSpread);
        check_point_obstacle_snapshot_refresh<ColoredLightTraits>(asSpread);
    }
}
TEST(CellularLightArray, PointRaysMatchGeometricAttenuationInEveryOrientation) {
    check_point_ray_orientations<ScalarLightTraits>();
    check_point_ray_orientations<ColoredLightTraits>();
}

TEST(CellularLightArray, NonfinitePointSourcesAreIgnoredButInactiveBeamFieldsAreUnused) {
    check_nonfinite_point_sources<ScalarLightTraits>();
    check_nonfinite_point_sources<ColoredLightTraits>();
}

TEST(CellularLightArray, FiniteHdrPointSourcesKeepTheirCenterAndContribution) {
    check_point_hdr<ScalarLightTraits>();
    check_point_hdr<ColoredLightTraits>();
}

TEST(CellularLightingParameters, PointSourcesRejectNonfiniteRgbBeforeMonochromeReduction) {
    Json parameters =
        JsonObject{{"spreadPasses", 0},   {"spreadMaxAir", 4},     {"spreadMaxObstacle", 1},
                   {"pointMaxAir", 6},    {"pointMaxObstacle", 2}, {"pointObstacleBoost", 0},
                   {"brightnessLimit", 2}};
    volatile std::uint32_t input = 0x7fc00001u;
    for (bool monochrome : {false, true}) {
        CellularLightingCalculator calculator(monochrome);
        ASSERT_TRUE(calculator.set_parameters(parameters));
        ASSERT_TRUE(calculator.begin(RectI(0, 0, 2, 2)));
        for (std::size_t channel = 0; channel < 3; ++channel) {
            Vec3F invalid = Vec3F::filled(1.0f);
            invalid[channel] = std::bit_cast<float>(static_cast<std::uint32_t>(input));
            calculator.add_point_light({0.5f, 0.5f}, invalid, 0, 0, 0, channel == 1);
        }
        Vec3F color(0.75f, 0.5f, 0.25f);
        calculator.add_point_light({0.5f, 0.5f}, color, 0, 0, 0);
        Lightmap output;
        ASSERT_TRUE(calculator.calculate(output));
        auto const center = output.get(0, 0);
        ASSERT_TRUE(center);
        EXPECT_EQ(*center, monochrome ? Vec3F::filled(0.75f) : color);
    }
}

TEST(LightingCoordinates, WrappedSourcesPreserveFractionalPixelsAndIgnoreInvalidPositions) {
    auto config = scalar_tile_seed_config().set("brightnessLimit", 1.0);
    ASSERT_TRUE(config);
    WorldGeometry geometry(1024, 512);
    for (auto type : {LightType::Spread, LightType::Point, LightType::PointAsSpread}) {
        for (bool additive : {false, true}) {
            Lightmap reference;
            for (int origin : {0, 1 << 24, -(1 << 24), 1020}) {
                SCOPED_TRACE(std::format("type={} additive={} origin={}", static_cast<int>(type),
                                         additive, origin));
                CellularLightingCalculator calculator;
                ASSERT_TRUE(
                    calculator.begin(RectI(origin, 0, origin + 12, 12), false, *config, additive));
                LightSource valid{.position = {origin == 1020 ? 0.25f : 4.25f, 5.75f},
                                  .color = {0.875f, 0.5f, 0.25f},
                                  .type = type};
                auto invalid = valid;
                invalid.color = Vec3F::filled(1);
                std::array sources{valid, invalid, invalid, invalid};
                // Materialize IEEE payloads at runtime under the project's finite-math flags.
                volatile std::uint32_t nanBits = 0x7fc00001u, infBits = 0x7f800000u;
                sources[1].position[0] = std::bit_cast<float>(std::uint32_t(nanBits));
                sources[2].position[0] = 0x1p31f;
                sources[3].position[1] = std::bit_cast<float>(std::uint32_t(infBits));
                submit_client_lighting_sources(calculator, geometry,
                                               std::span(sources).first(
                                                   origin == 0 ? 1 : sources.size()),
                                               additive);
                Lightmap output;
                ASSERT_TRUE(calculator.calculate(output));
                if (origin == 0) {
                    ASSERT_TRUE(std::ranges::any_of(output.span(), [](float v) { return v > 0; }));
                    reference = std::move(output);
                } else {
                    EXPECT_TRUE(std::ranges::equal(reference.span(), output.span()));
                }
            }
        }
    }
}

TEST(CellularLightArray, TinyGridsSeedAndLightWithoutASpreadSweep) {
    ScalarCellularLightArray array;
    auto parameters = LightParameters::create(2, 4, 1, 8, 1, 0, true);
    ASSERT_TRUE(parameters);
    array.set_parameters(*parameters);
    for (Vec2S size : {Vec2S(1, 1), Vec2S(1, 8), Vec2S(8, 1), Vec2S(2, 2)}) {
        ASSERT_TRUE(array.begin(size[0], size[1]));
        array.add_spread_light({{0.5f, 0.5f}, 0.75f});
        array.add_point_light({{0, 0}, 1.0f, 0, 0, 0, false});
        array.calculate(0, 0, std::numeric_limits<std::size_t>::max(),
                        std::numeric_limits<std::size_t>::max());
        EXPECT_NEAR(array.get_light(0, 0), 1.75f - std::sqrt(0.5f) / 8.0f, 1e-6f);
    }
}

TEST(CellularLightArray, ReshapeClearsCellsAndSourcesAndRejectsInvalidSizesAtomically) {
    ColoredCellularLightArray array;
    auto parameters = LightParameters::create(0, 4, 1, 8, 1, 0, false);
    ASSERT_TRUE(parameters);
    array.set_parameters(*parameters);
    for (Vec2S size : {Vec2S(2, 8), Vec2S(8, 2), Vec2S(2, 3), Vec2S(4, 4)}) {
        ASSERT_TRUE(array.begin(size[0], size[1]));
        array.calculate(0, 0, size[0], size[1]);
        for (std::size_t i = 0; i < size[0] * size[1]; ++i) {
            EXPECT_EQ(array.cell_at_index(i).light, Vec3F());
            EXPECT_FALSE(array.cell_at_index(i).obstacle);
            array.cell_at_index(i) = {Vec3F::filled(static_cast<float>(i + 1)), true};
        }
        EXPECT_EQ(array.get_light(1, 0), Vec3F::filled(static_cast<float>(size[1] + 1)));
        array.add_spread_light({{0.5f, 0.5f}, Vec3F::filled(20)});
        array.add_point_light({{0.5f, 0.5f}, Vec3F::filled(10), 0, 0, 0, false});
        EXPECT_FALSE(array.begin(0, 3));
        EXPECT_FALSE(array.begin(std::numeric_limits<std::size_t>::max(), 2));
        auto intMax = static_cast<std::size_t>(std::numeric_limits<int>::max());
        EXPECT_FALSE(array.begin(intMax, intMax));
        EXPECT_TRUE(array.get_obstacle(0, 0));
        array.calculate(0, 0, 1, 1);
        EXPECT_EQ(array.get_light(0, 0), Vec3F::filled(30));
    }
}

TEST(CellularLightArray, PreseedingClipsTheFootprintBeforeIntegerConversion) {
    ScalarCellularLightArray array;
    auto parameters = LightParameters::create(0, 4, 1, 8, 1, 0, false);
    ASSERT_TRUE(parameters);
    array.set_parameters(*parameters);
    ASSERT_TRUE(array.begin(1, 1));
    for (std::size_t axis = 0; axis != 2; ++axis) {
        for (auto bits : {0x7f7fffffu, 0xff7fffffu, 0x7fc00001u, 0x7f800000u}) {
            // Inject an actual runtime payload into the queued aggregate. Passing
            // constant NaN as a float argument is not reliable with -fno-honor-nans.
            volatile std::uint32_t input = bits;
            ScalarCellularLightArray::SpreadLight source{{0, 0}, 10.0f};
            source.position[axis] = std::bit_cast<float>(static_cast<std::uint32_t>(input));
            ASSERT_EQ(std::bit_cast<std::uint32_t>(source.position[axis]), bits);
            array.add_spread_light(source);
        }
    }
    array.calculate(0, 0, 1, 1);
    EXPECT_EQ(array.get_light(0, 0), 0.0f);
    array.add_spread_light({{-0.25f, 0.5f}, 1.0f});
    array.calculate(0, 0, 1, 1);
    EXPECT_EQ(array.get_light(0, 0), 1.0f - 0.75f / 4.0f);
}

TEST(CellularLightArray, ColoredSpreadRetainsChannelRatiosDestinationMaximaAndNegativeCandidates) {
    ColoredCellularLightArray array;
    auto parameters = LightParameters::create(1, 4, 2, 8, 1, 0, false);
    ASSERT_TRUE(parameters);
    array.set_parameters(*parameters);
    // In a 3x3 grid only the center is a source in either sweep.
    // Use a non-unit peak so proportional normalization is observable. These
    // channels avoid diagonal subtraction ties under native reciprocal estimates.
    Vec3F color{16.0f, 0.5f, -0.25f};
    Vec3F existing{15.875f, -0.5f, -0.75f};
    for (bool obstacle : {false, true}) {
        ASSERT_TRUE(array.begin(3, 3));
        for (std::size_t i = 0; i < 9; ++i)
            array.cell_at_index(i).light = existing;
        array.cell(1, 1) = {color, obstacle};
        array.calculate(0, 0, 3, 3);
        for (int x = 0; x < 3; ++x) {
            for (int y = 0; y < 3; ++y) {
                if (x == 1 && y == 1)
                    continue;
                float drop = obstacle ? 0.5f : 0.25f;
                if (x != 1 && y != 1)
                    drop = static_cast<float>(drop * std::numbers::sqrt2);
                drop /= color[0];
                auto light = array.get_light(x, y);
                for (std::size_t channel = 0; channel < 3; ++channel)
                    EXPECT_EQ(light[channel],
                              std::max(existing[channel], color[channel] - color[channel] * drop));
            }
        }
    }
}

TEST(CellularLightingParameters, SourceLimitsKeepHueAndExtendPointAndSpreadReach) {
    Json config =
        JsonObject{{"spreadPasses", 2},    {"spreadMaxAir", 4},     {"spreadMaxObstacle", 2},
                   {"pointMaxAir", 4},     {"pointMaxObstacle", 2}, {"pointObstacleBoost", 0},
                   {"brightnessLimit", 8}, {"pointMaxValue", 2},    {"spreadMaxValue", 1.5}};
    Vec3F const source(4, 2, 1);
    RectI const query(0, 0, 1, 1);
    for (bool spread : {false, true}) {
        float const cap = spread ? 1.5f : 2.0f;
        auto only = config.set(spread ? String("pointMaxValue") : String("spreadMaxValue"), 0);
        ASSERT_TRUE(only);
        CellularLightIntensityCalculator intensity;
        ASSERT_TRUE(intensity.set_parameters(*only));
        for (int distance : {0, 5}) {
            Vec2F const position(0.5f - distance, 0.5f);
            float const expected = cap - distance * 0.25f;
            ASSERT_TRUE(intensity.begin({0.5f, 0.5f}));
            intensity.add_spread_light(position, 4);
            intensity.add_point_light(position, 4, 0, 0, 0);
            EXPECT_FLOAT_EQ(intensity.calculate(), expected);
            for (bool mono : {false, true}) {
                CellularLightingCalculator frame;
                ASSERT_TRUE(frame.begin(query, mono, *only, false));
                EXPECT_EQ(frame.calculation_region(), query.padded(int(cap * 4)));
                frame.add_spread_light(position, source);
                frame.add_point_light(position, source, 0, 0, 0);
                Lightmap output;
                ASSERT_TRUE(frame.calculate(output));
                auto pixel = output.get(0, 0);
                ASSERT_TRUE(pixel);
                EXPECT_EQ(*pixel, mono ? Vec3F::filled(expected) : source * (expected / 4));
            }
        }
    }
}

TEST(CellularLightingParameters, LegacyCutoffAndCappedBeamUseDifferentRayBudgets) {
    Json config =
        JsonObject{{"spreadPasses", 0},   {"spreadMaxAir", 8},     {"spreadMaxObstacle", 2},
                   {"pointMaxAir", 4},    {"pointMaxObstacle", 2}, {"pointObstacleBoost", 0},
                   {"brightnessLimit", 8}};
    auto bright = config.set("pointMaxValue", 2);
    ASSERT_TRUE(bright);
    CellularLightingCalculator frame;
    CellularLightingCalculator::Cache cache;
    Lightmap output;
    // The spread halo already covers both ranges. Changing only the limit must
    // invalidate cached tiles even if the submitted light and regions are identical.
    for (bool extended : {false, true, false}) {
        ASSERT_TRUE(frame.begin(RectI(0, 0, 11, 1), false, extended ? *bright : config, false));
        frame.add_point_light({5.5f, 0.5f}, {2, 1, 0}, 2, 0, 0);
        ASSERT_TRUE(frame.calculate(output, cache, SimulationBatches{}));
        EXPECT_EQ(output.get(5, 0), Vec3F(2, 1, 0));
        EXPECT_EQ(output.get(4, 0), Vec3F{});
        EXPECT_EQ(output.get(10, 0), extended ? Vec3F(0.75f, 0.375f, 0) : Vec3F{});
    }
    ASSERT_TRUE(frame.begin(RectI(0, 0, 1, 1), false, *bright, true));
    EXPECT_EQ(frame.calculation_region(), RectI(-16, -16, 17, 17));
    frame.add_point_light({-11.5f, 0.5f}, {4, 2, 0}, 0, 0, 0, true);
    ASSERT_TRUE(frame.calculate(output));
    EXPECT_EQ(output.get(0, 0), Vec3F(0.075f, 0.0375f, 0));
}

TEST(CellularLightingParameters, InvalidConfigurationAndBoundsPreservePreviousState) {
    Json valid =
        JsonObject{{"spreadPasses", 0},   {"spreadMaxAir", 4},     {"spreadMaxObstacle", 1},
                   {"pointMaxAir", 6},    {"pointMaxObstacle", 2}, {"pointObstacleBoost", 0},
                   {"brightnessLimit", 1}};
    CellularLightingCalculator color;
    CellularLightIntensityCalculator intensity;
    ASSERT_TRUE(color.set_parameters(valid));
    ASSERT_TRUE(intensity.set_parameters(valid));
    RectI query(1, 2, 4, 5);
    ASSERT_TRUE(color.begin(query));
    ASSERT_TRUE(intensity.begin({1.5f, 2.5f}));
    auto colorRegion = color.calculation_region();
    auto intensityRegion = intensity.calculation_region();
    auto reject = [&](String const& key, Json value) {
        SCOPED_TRACE(key.utf8());
        auto invalid = valid.set(key, std::move(value));
        ASSERT_TRUE(invalid);
        EXPECT_FALSE(color.set_parameters(*invalid));
        EXPECT_FALSE(intensity.set_parameters(*invalid));
    };
    reject("spreadPasses", -1);
    reject("spreadPasses", 0.5);
    reject("spreadPasses", 0x1p32);
    reject("spreadMaxAir", 0);
    reject("spreadMaxObstacle", -1);
    reject("pointMaxAir", 0x1p31);
    // Supply runtime IEEE payloads even in builds that assume finite FP operands.
    auto nonfinite = [](std::uint64_t bits) {
        volatile std::uint64_t input = bits;
        Json value = std::bit_cast<double>(std::uint64_t(input));
        auto payload = value.as<double>();
        EXPECT_TRUE(payload);
        EXPECT_EQ(std::bit_cast<std::uint64_t>(payload.value_or(0.0)), bits);
        return value;
    };
    reject("pointMaxObstacle", nonfinite(0x7ff0000000000000ull));
    Json nan = nonfinite(0x7ff8000000000001ull);
    for (auto const& key : StringList{"pointMaxValue", "spreadMaxValue"}) {
        reject(key, nan);
        reject(key, -1);
        reject(key, "invalid");
        reject(key, 300);  // Padded reach would exceed the allocation bound.
        reject(key, std::numeric_limits<double>::max());
    }
    reject("pointObstacleBoost", std::move(nan));
    auto badLimit = valid.set("brightnessLimit", -1);
    ASSERT_TRUE(badLimit);
    EXPECT_FALSE(color.set_parameters(*badLimit));
    ASSERT_TRUE(color.begin(query, true, valid, false));
    EXPECT_EQ(color.calculation_region(), colorRegion);
    constexpr int LO = std::numeric_limits<int>::min(), HI = std::numeric_limits<int>::max();
    EXPECT_FALSE(color.begin(RectI(LO, 0, LO + 1, 1)));
    EXPECT_FALSE(color.begin(RectI(0, HI - 1, 1, HI)));
    EXPECT_FALSE(color.begin(RectI(LO + 16, 0, HI - 16, 1)));
    EXPECT_EQ(color.calculation_region(), colorRegion);
    EXPECT_FALSE(intensity.begin({0x1p31f, 0}));
    EXPECT_FALSE(intensity.begin({std::numeric_limits<float>::quiet_NaN(), 0}));
    EXPECT_EQ(intensity.calculation_region(), intensityRegion);
}

TEST(CellularLightingParameters, ExchangedFramesRetainModeLimitAndCellsAfterRejectedBegin) {
    auto config = scalar_tile_seed_config().set("brightnessLimit", 1.0);
    ASSERT_TRUE(config);
    auto dim = config->set("brightnessLimit", 0.25);
    ASSERT_TRUE(dim);
    auto invalid = dim->set("spreadPasses", -1);
    ASSERT_TRUE(invalid);
    RectI query(2, 3, 3, 4);
    constexpr int LO = std::numeric_limits<int>::min();
    RectI outside(LO, 0, LO + 1, 1);
    CellularLightingCalculator frame, pending;
    Lightmap output;
    for (bool mono : {false, true, true, false, false, true}) {
        for (bool capped : {false, true}) {
            auto const& raw = capped ? *dim : *config;
            ASSERT_TRUE(frame.begin(query, mono, raw, !capped));
            frame.set_cell_index(frame.base_index_for(query.min()), {0.75f, 0.375f, 0.0f}, false);
            ASSERT_FALSE(frame.begin(outside, mono, raw, !capped));  // Cache hit, invalid bounds.
            ASSERT_FALSE(frame.begin(outside, mono, raw, capped));   // Cache miss, same mode.
            ASSERT_FALSE(frame.begin(outside, !mono, raw, capped));  // Failed mode switch.
            ASSERT_FALSE(frame.begin(query, !mono, *invalid, capped));
            ASSERT_TRUE(frame.calculate(output));
            auto pixel = output.get(0, 0);
            ASSERT_TRUE(pixel);
            EXPECT_EQ(*pixel, mono ? Vec3F::filled(capped ? 0.25f : 0.375f)
                                   : (capped ? Vec3F(0.25f, 0.125f, 0) : Vec3F(0.75f, 0.375f, 0)));
            std::swap(frame, pending);
        }
    }
}

TEST(CellularLightIntensity, InterpolatesNonuniformCellsAtLargeCoordinates) {
    CellularLightIntensityCalculator lighting;
    ASSERT_TRUE(lighting.set_parameters(scalar_tile_seed_config()));
    for (int translation : {0, 0x1000000, -0x1000000}) {
        SCOPED_TRACE(translation);
        Vec2I offset{translation, translation};
        ASSERT_TRUE(lighting.begin(Vec2F(offset)));
        lighting.set_cell(offset + Vec2I{-1, -1}, {0.125f, false});
        lighting.set_cell(offset + Vec2I{0, -1}, {0.25f, false});
        lighting.set_cell(offset + Vec2I{-1, 0}, {0.5f, false});
        lighting.set_cell(offset, {1.0f, false});
        // The sample lies exactly halfway between adjacent centers on both axes.
        EXPECT_EQ(lighting.calculate(), 0.46875f);
    }
}

TEST(CellularLightIntensity, PointAndSpreadSourcesKeepTheirPositionUnderTranslation) {
    CellularLightIntensityCalculator lighting;
    ASSERT_TRUE(lighting.set_parameters(scalar_tile_seed_config()));
    for (bool spread : {false, true}) {
        SCOPED_TRACE(spread);
        auto seedLighting = [&](Vec2F const& position) {
            // Break the symmetry so replacing the four-cell sample with one of
            // its corners cannot hide a source-position error.
            lighting.set_cell(Vec2I(position) - Vec2I{1, 1}, {1.0f, false});
            if (spread)
                lighting.add_spread_light(position, 1.0f);
            else
                lighting.add_point_light(position, 1.0f, 0, 0, 0);
        };
        ASSERT_TRUE(lighting.begin({0, 0}));
        seedLighting({0, 0});
        auto reference = lighting.calculate();
        ASSERT_GT(reference, 0.25f);
        for (float translation : {0x1.8p24f, -0x1.8p24f}) {
            SCOPED_TRACE(translation);
            Vec2F position{translation, translation};
            ASSERT_TRUE(lighting.begin(position));
            seedLighting(position);
            EXPECT_EQ(lighting.calculate(), reference);
        }
    }
}

TEST(CellularLightIntensity, RejectedBeginKeepsPendingCalculation) {
    CellularLightIntensityCalculator lighting;
    auto config = scalar_tile_seed_config().set("pointMaxAir", 128);
    ASSERT_TRUE(config);
    ASSERT_TRUE(lighting.set_parameters(*config));
    ASSERT_TRUE(lighting.begin({2.75f, 4.0f}));
    auto region = lighting.calculation_region();
    lighting.set_cell({3, 4}, {2.0f, false});
    lighting.add_spread_light({2.5f, 3.5f}, 1.0f);

    EXPECT_FALSE(lighting.begin({0x1p31f, 0}));
    EXPECT_EQ(lighting.calculation_region(), region);
    // The corner fits in int, but its 128-cell border reaches one below INT_MIN.
    ASSERT_FALSE(lighting.begin({0, -0x1.fffffep30f}));
    EXPECT_EQ(lighting.calculation_region(), region);
    EXPECT_EQ(lighting.calculate(), 1.0f);
}

TEST(Lightmap, BrightnessLimitPreservesRepresentableChannelsWhenRatioUnderflowsFloat) {
    CellularLightingCalculator calculator;
    ASSERT_TRUE(calculator.set_parameters(JsonObject{{"spreadPasses", 0},
                                                     {"spreadMaxAir", 1},
                                                     {"spreadMaxObstacle", 1},
                                                     {"pointMaxAir", 1},
                                                     {"pointMaxObstacle", 1},
                                                     {"pointObstacleBoost", 0},
                                                     {"brightnessLimit", 0x1p-60}}));
    ASSERT_TRUE(calculator.begin(RectI(0, 0, 1, 1)));
    calculator.set_cell_index(calculator.base_index_for({0, 0}), {0x1p120f, 0x1p119f, 0x1p118f},
                              false);
    Lightmap map;
    ASSERT_TRUE(calculator.calculate(map));
    auto rgb = map.get(0, 0);
    ASSERT_TRUE(rgb);
    EXPECT_EQ(*rgb, Vec3F(0x1p-60f, 0x1p-61f, 0x1p-62f));
}

TEST(Lightmap, CalculatorWritesRowMajorRgbAcrossShapeChanges) {
    constexpr float BRIGHTNESS_LIMIT{1.0f};
    constexpr std::size_t PIXEL_BYTES{3 * sizeof(float)};
    Vec2I origin{-7, 13};
    CellularLightingCalculator calculator;
    Json parameters = JsonObject{{"spreadPasses", 0},
                                 {"spreadMaxAir", 1},
                                 {"spreadMaxObstacle", 1},
                                 {"pointMaxAir", 1},
                                 {"pointMaxObstacle", 1},
                                 {"pointObstacleBoost", 0},
                                 {"brightnessLimit", BRIGHTNESS_LIMIT}};
    Lightmap output;
    for (bool monochrome : {false, true}) {
        for (auto size : {Vec2U{3, 2}, Vec2U{2, 3}, Vec2U{1, 2}}) {
            auto width = size.x();
            auto height = size.y();
            SCOPED_TRACE(std::format("{}x{} monochrome={}", width, height, monochrome));
            ASSERT_TRUE(calculator.begin(RectI(origin, origin + Vec2I(size)), monochrome,
                                         parameters, false));
            for (unsigned x = 0; x < width; ++x) {
                for (unsigned y = 0; y < height; ++y) {
                    float value = (1 + y * width + x) * 0.25f;
                    auto index = calculator.base_index_for(origin + Vec2I(x, y));
                    auto emission = monochrome ? Vec3F::filled(value)
                                               : Vec3F{value * 0.25f, value * 0.5f, value};
                    calculator.set_cell_index(index, emission, false);
                }
            }
            std::ranges::fill(output.span(), -1.0f);
            ASSERT_TRUE(calculator.calculate(output));
            EXPECT_FALSE(output.set(width, 0, 0.0f));
            EXPECT_FALSE(output.set(0, height, Vec3F{}));
            ImageView view = output;
            EXPECT_EQ(view.size, size);
            EXPECT_EQ(view.format, PixelFormat::RGB_F);
            ASSERT_EQ(view.data.size(), width * height * PIXEL_BYTES);
            for (std::size_t pixel = 0; pixel < width * height; ++pixel) {
                float value = std::min((pixel + 1) * 0.25f, BRIGHTNESS_LIMIT);
                std::array rgb = monochrome ? std::array{value, value, value}
                                            : std::array{value * 0.25f, value * 0.5f, value};
                EXPECT_EQ(std::memcmp(view.data.data() + pixel * PIXEL_BYTES, rgb.data(),
                                      PIXEL_BYTES),
                          0)
                    << "pixel " << pixel;
            }
        }
    }
}

TEST(Lightmap, ConstViewBorrowsOnlyLogicalRgbBytes) {
    Lightmap map(8, 3);
    Lightmap smaller(2, 1);
    map = smaller;
    auto const& owner = map;
    ImageView view = owner;
    EXPECT_EQ(view.size, Vec2U(2, 1));
    EXPECT_EQ(view.format, PixelFormat::RGB_F);
    std::array const channels{1.0f, -0.0f, 0.25f, 2.0f, -1.0f, 0.5f};
    ASSERT_EQ(map.span().size(), channels.size());
    std::ranges::copy(channels, map.span().begin());
    EXPECT_TRUE(std::ranges::equal(owner.span(), channels));
    EXPECT_TRUE(std::ranges::equal(std::as_bytes(view.data), std::as_bytes(std::span(channels))));
}

TEST(Lightmap, CopyMovePreservesEveryRgbComponent) {
    Lightmap original(7, 5);
    ASSERT_TRUE(std::ranges::all_of(original.span(), [](float value) { return value == 0.0f; }));
    for (unsigned y = 0; y < original.height(); ++y)
        for (unsigned x = 0; x < original.width(); ++x) {
            float value = 1.0f + y * original.width() + x;
            ASSERT_TRUE(original.set(x, y, Vec3F(value, value + 0.25f, value + 0.5f)));
        }
    std::vector<float> snapshot(std::from_range, original.span());
    Lightmap copy(original);
    EXPECT_TRUE(std::ranges::equal(copy.span(), snapshot));
    auto const& alias = original;
    original = alias;
    EXPECT_TRUE(std::ranges::equal(original.span(), snapshot));
    Lightmap assigned(1, 2);
    assigned = original;
    EXPECT_EQ(assigned.size(), original.size());
    EXPECT_TRUE(std::ranges::equal(assigned.span(), snapshot));
    ASSERT_TRUE(original.set(6, 4, Vec3F::filled(-1.0f)));
    EXPECT_EQ(*copy.get(6, 4), Vec3F(35.0f, 35.25f, 35.5f));

    Lightmap moved(std::move(copy));
    EXPECT_TRUE(copy.empty());
    EXPECT_EQ(copy.size(), Vec2U());
    EXPECT_TRUE(copy.span().empty());
    EXPECT_TRUE(std::ranges::equal(moved.span(), snapshot));
    auto& moveAlias = moved;
    moved = std::move(moveAlias);
    EXPECT_TRUE(std::ranges::equal(moved.span(), snapshot));
    assigned = std::move(moved);
    EXPECT_TRUE(moved.empty());
    EXPECT_TRUE(moved.span().empty());
    EXPECT_TRUE(std::ranges::equal(assigned.span(), snapshot));

    Lightmap small(2, 1);
    ASSERT_TRUE(small.set(0, 0, Vec3F(0.1f, 0.2f, 0.3f)));
    ASSERT_TRUE(small.set(1, 0, Vec3F(0.4f, 0.5f, 0.6f)));
    assigned = small;
    EXPECT_EQ(assigned.size(), small.size());
    EXPECT_TRUE(std::ranges::equal(assigned.span(), small.span()));
    assigned = Lightmap(0, 9);
    EXPECT_EQ(assigned.size(), Vec2U(0, 9));
    EXPECT_TRUE(assigned.empty());
    EXPECT_TRUE(assigned.span().empty());
    assigned = small;
    Lightmap empty;
    assigned = empty;
    EXPECT_EQ(assigned.size(), Vec2U());
    EXPECT_TRUE(assigned.span().empty());
    EXPECT_FALSE(assigned.get(0, 0));
    EXPECT_FALSE(assigned.set(0, 0, 1.0f));
    EXPECT_FALSE(assigned.add(0, 0, Vec3F::filled(1.0f)));
    EXPECT_FALSE(small.get(2, 0));
    EXPECT_FALSE(small.set(0, 1, Vec3F::filled(1.0f)));
    EXPECT_FALSE(small.add(2, 0, Vec3F::filled(1.0f)));
}

TEST(ClientLightingResult, RotatesOwnedMapsAndConsumesOnlyFreshResults) {
    ClientLightingResult completed;
    Lightmap pending(3, 2);
    std::ranges::fill(pending.span(), 1.25f);
    Lightmap displayed(2, 2);
    std::ranges::fill(displayed.span(), -3.0f);
    Vec2I position(-10, -20);
    EXPECT_FALSE(completed.take(displayed, position));
    EXPECT_EQ(position, Vec2I(-10, -20));
    EXPECT_TRUE(std::ranges::all_of(displayed.span(), [](float value) { return value == -3.0f; }));

    completed.publish(pending, {10, 20});
    EXPECT_TRUE(pending.empty());
    EXPECT_TRUE(std::ranges::all_of(displayed.span(), [](float value) { return value == -3.0f; }));
    ASSERT_TRUE(completed.take(displayed, position));
    EXPECT_EQ(position, Vec2I(10, 20));
    EXPECT_EQ(displayed.size(), Vec2U(3, 2));
    EXPECT_TRUE(std::ranges::all_of(displayed.span(), [](float value) { return value == 1.25f; }));
    EXPECT_FALSE(completed.take(displayed, position));
    EXPECT_EQ(position, Vec2I(10, 20));
    EXPECT_TRUE(std::ranges::all_of(displayed.span(), [](float value) { return value == 1.25f; }));

    pending = Lightmap(4, 3);
    std::ranges::fill(pending.span(), 2.5f);
    completed.publish(pending, {30, 40});
    EXPECT_EQ(pending.size(), Vec2U(2, 2));
    EXPECT_TRUE(std::ranges::all_of(pending.span(), [](float value) { return value == -3.0f; }));
    // Reuse the returned storage while the consumer still owns the first result.
    std::ranges::fill(pending.span(), 7.5f);
    EXPECT_TRUE(std::ranges::all_of(displayed.span(), [](float value) { return value == 1.25f; }));
    completed.publish(pending, {50, 60});
    ASSERT_TRUE(completed.take(displayed, position));
    EXPECT_EQ(position, Vec2I(50, 60));
    EXPECT_EQ(displayed.size(), Vec2U(2, 2));
    EXPECT_TRUE(std::ranges::all_of(displayed.span(), [](float value) { return value == 7.5f; }));
    EXPECT_EQ(pending.size(), Vec2U(4, 3));
    EXPECT_TRUE(std::ranges::all_of(pending.span(), [](float value) { return value == 2.5f; }));

    completed.publish(pending, {70, 80});
    completed.reset();
    EXPECT_FALSE(completed.take(displayed, position));
    EXPECT_EQ(position, Vec2I(50, 60));
    EXPECT_TRUE(std::ranges::all_of(displayed.span(), [](float value) { return value == 7.5f; }));
    Lightmap empty;
    completed.publish(empty, {90, 100});
    ASSERT_TRUE(completed.take(displayed, position));
    EXPECT_EQ(position, Vec2I(90, 100));
    EXPECT_TRUE(displayed.empty());
    EXPECT_TRUE(displayed.span().empty());
    EXPECT_FALSE(completed.take(displayed, position));
}

TEST(CellularLightingParameters, OversizedSourceListFallsBackWithoutTruncatingVisibleLights) {
    auto config = scalar_tile_seed_config().set("brightnessLimit", 1.0);
    ASSERT_TRUE(config);
    CellularLightingCalculator calculator;
    CellularLightingCalculator::Cache cache;
    Lightmap output;
    for (int count : {0, 10000, 0}) {
        ASSERT_TRUE(calculator.begin(RectI(0, 0, 5, 5), false, *config, true));
        for (int i = 0; i < count; ++i)
            calculator.add_point_light({-900, 0}, {1, 1, 1}, 0, 0, 0);
        if (count)
            calculator.add_point_light({2.5f, 2.5f}, {1, 0.5f, 0.25f}, 0, 0, 0);
        ASSERT_TRUE(calculator.calculate(output, cache, SimulationBatches{}));
        auto center = output.get(2, 2);
        ASSERT_TRUE(center);
        EXPECT_EQ(*center, count ? Vec3F(1, 0.5f, 0.25f) : Vec3F{});
    }
}

TEST(ClientLightingColumns, RepeatKeepsSparseColumnsAtEveryQueryCoordinate) {
    constexpr int WORLD_WIDTH = 5;
    TileSectorArray<int, 2> tiles({WORLD_WIDTH, 3});
    tiles.load_default_sector({0, 0});
    tiles.load_default_sector({1, 1});
    tiles.load_default_sector({2, 0});
    ASSERT_TRUE(
        tiles.tile_eval(RectI(0, 0, WORLD_WIDTH, 3),
                        [](Vec2I const& pos, int& tile) -> std::expected<void, StarException> {
                            tile = 1 + 10 * pos[0] + pos[1];
                            return {};
                        }));

    WorkerPool workers("Lighting repeated columns");
    ASSERT_TRUE(workers.start(2));
    auto const& snapshot = tiles;
    using Mode = decltype(tiles)::WrapMode;
    using Cell = std::tuple<int, int, int>;
    for (RectI region :
         {RectI(-2, -1, 2, 4), RectI(-2, -1, 3, 4), RectI(-13, -1, 14, 4), RectI(18, -1, 34, 4)}) {
        for (auto mode : {Mode::Repeat, Mode::Canonical}) {
            auto bounds = mode == Mode::Canonical && region.width() >= WORLD_WIDTH
                              ? RectI(0, 0, WORLD_WIDTH, 3)
                              : region;
            std::vector<Cell> expected;
            for (int x = bounds.x_min(); x < bounds.x_max(); ++x) {
                for (int y = bounds.y_min(); y < bounds.y_max(); ++y) {
                    if (Vec2I pos{x, y}; snapshot.tile_loaded(pos))
                        expected.emplace_back(x, y, snapshot.tile(pos));
                }
            }
            for (bool parallel : {false, true}) {
                SCOPED_TRACE(std::format("x=[{}, {}) repeat={} parallel={}", region.x_min(),
                                         region.x_max(), mode == Mode::Repeat, parallel));
                std::mutex mutex;
                std::vector<Cell> visited;
                auto visit =
                    [&](Vec2I const& pos,
                        std::span<int const> column) -> std::expected<void, StarException> {
                    std::scoped_lock lock(mutex);
                    for (int y = 0; y < static_cast<int>(column.size()); ++y)
                        visited.emplace_back(pos[0], pos[1] + y, column[y]);
                    return {};
                };
                auto result =
                    parallel ? snapshot.tile_each_columns_parallel(workers, region, visit, mode)
                             : snapshot.tile_each_columns(region, visit, mode);
                ASSERT_TRUE(result);
                std::ranges::sort(visited);
                EXPECT_EQ(visited, expected);
            }
        }
    }
    ASSERT_TRUE(workers.finish());
}

template <typename Traits>
void check_boundary_obstacle_coverage() {
    typename Traits::Value value;
    if constexpr (std::same_as<Traits, ScalarLightTraits>)
        value = 1.0f;
    else
        value = Vec3F(1.0f, 0.5f, 0.25f);
    struct Ray {
        Vec2F source;
        Vec2I target;
        float coveredCells;  // Wu coverage before circularization.
    };
    Ray const rays[]{
        {{0, 3.5f}, {2, 3}, 2.5f},
        {{7, 3.5f}, {4, 3}, 2.5f},
        {{3.5f, 0}, {3, 2}, 2.5f},
        {{3.5f, 7}, {3, 4}, 2.5f},
        {{0, 0}, {2, 2}, 2.5f},
        {{7, 0}, {4, 2}, 2.5f},
        {{0, 7}, {2, 4}, 2.5f},
        {{7, 7}, {4, 4}, 2.5f},
        // Exterior minor neighbors carry nonzero weight: the in-grid
        // contributions are 0.25 + 0.75 + 0.5, not two whole cells.
        {{3.5f, 0}, {5, 0}, 1.5f},
        {{0, 3.5f}, {0, 5}, 1.5f},
        // At the far edge the last sample's zero-weight neighbor is outside.
        {{0, 7}, {2, 7}, 2.5f},
        {{7, 0}, {7, 2}, 2.5f},
    };
    // The shorter obstacle range saturates the ray before all samples contribute.
    for (float obstacleRange : {16.0f, 0.25f}) {
        auto params = LightParameters::create(0, 32, 16, 32, obstacleRange, 0, false);
        ASSERT_TRUE(params);
        CellularLightArray<Traits> array;
        array.set_parameters(*params);
        for (auto const& ray : rays) {
            ASSERT_TRUE(array.begin(8, 8));
            for (std::size_t x = 0; x < 8; ++x)
                for (std::size_t y = 0; y < 8; ++y)
                    array.set_obstacle(x, y, true);
            array.add_point_light({ray.source, value, 0, 0, 0, false});
            auto x = ray.target[0];
            auto y = ray.target[1];
            array.calculate(x, y, x + 1, y + 1);
            Vec2F delta = Vec2F(x + 0.5f, y + 0.5f) - ray.source;
            float distance = delta.magnitude();
            float majorDistance = std::max(std::fabs(delta[0]), std::fabs(delta[1]));
            float expected = 1.0f - distance / 32.0f -
                             ray.coveredCells / obstacleRange * distance / majorDistance;
            EXPECT_NEAR(Traits::max_intensity(array.get_light(x, y)), std::max(0.0f, expected),
                        0.000001f)
                << "source=" << ray.source[0] << ',' << ray.source[1] << " target=" << x << ',' << y
                << " obstacle range=" << obstacleRange;
        }
    }
}

template <typename Traits>
void check_point_center_and_beam() {
    typename Traits::Value value;
    typename Traits::Value ambient;
    if constexpr (std::same_as<Traits, ScalarLightTraits>) {
        value = 0.75f;
        ambient = 0.125f;
    } else {
        value = Vec3F(0.75f, 0.5f, 0.25f);
        ambient = Vec3F::filled(0.125f);
    }
    for (bool additive : {false, true}) {
        auto params = LightParameters::create(0, 4, 4, 4, 4, 0, additive);
        ASSERT_TRUE(params);
        for (bool asSpread : {false, true}) {
            CellularLightArray<Traits> array;
            array.set_parameters(*params);
            ASSERT_TRUE(array.begin(8, 8));
            array.set_light(3, 3, ambient);
            array.set_light(2, 3, ambient);
            array.add_point_light({{3.5f, 3.5f}, value, 0.0001f, 0, 0, asSpread});
            array.calculate(2, 3, 4, 4);
            EXPECT_EQ(array.get_light(3, 3), value + ambient);
            // One cell behind the beam. Only RGB enables this exact cutoff value.
            float beamDrop = std::same_as<Traits, ScalarLightTraits> ? 0.0f : 0.0002f;
            float contribution = 0.75f - (0.25f + beamDrop);
            float expected =
                additive ? 0.125f + contribution * (asSpread ? 0.15f : 1.0f) : contribution;
            EXPECT_NEAR(Traits::max_intensity(array.get_light(2, 3)), expected, 0.000001f);
        }
    }
}

TEST(CellularLightArray, BoundaryPointRaysIgnoreOnlyExteriorCoverage) {
    check_boundary_obstacle_coverage<ScalarLightTraits>();
    check_boundary_obstacle_coverage<ColoredLightTraits>();
}

TEST(CellularLightArray, ExactCenterAlwaysAddsAndBeamThresholdDependsOnTraits) {
    check_point_center_and_beam<ScalarLightTraits>();
    check_point_center_and_beam<ColoredLightTraits>();
}

}  // namespace
