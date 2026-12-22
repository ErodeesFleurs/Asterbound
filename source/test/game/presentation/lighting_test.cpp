#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.cellular_light_array;
import star.cellular_lighting;
import star.client_context;
import star.color;
import star.configuration;
import star.content_runtime;
import star.entity;
import star.entity_map;
import star.entity_rendering;
import star.entity_rendering_types;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.image;
import star.input;
import star.input_lua_bindings;
import star.json;
import star.light_source;
import star.liquid_types;
import star.liquids_database;
import star.material_database;
import star.material_types;
import star.net_packets;
import star.player;
import star.player_factory;
import star.random;
import star.rect;
import star.root;
import star.simulation_batches;
import star.sky;
import star.sky_parameters;
import star.string;
import star.tile_sector_array;
import star.universe_client;
import star.uuid;
import star.vector;
import star.worker_pool;
import star.engine_kernel;
import star.execution;
import star.world_client;
import star.world_geometry;
import star.world_impl;
import star.world_parameters;
import star.world_render_data;
import star.world_structure;
import star.world_template;
import star.world_tiles;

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

void add_boundary_lights(CellularLightingCalculator& calculator, RectI const& query) {
    Vec2F origin(query.min());
    calculator.add_spread_light(origin + Vec2F{0.25f, 1.75f}, {0.8f, 0.3f, 0.1f});
    calculator.add_point_light(origin + Vec2F{-0.25f, 8.5f}, {0.1f, 0.6f, 0.9f}, 1.3f, 0.7f, 0.15f);
    calculator.add_spread_light(origin + Vec2F{17.5f, 13.25f}, Vec3F{0.2f, 0.4f, 0.7f} * 0.85f);
    calculator.add_point_light(origin + Vec2F{17.5f, 13.25f}, {0.2f, 0.4f, 0.7f}, 0.0f, 0.0f, 1.0f,
                               true);
}

void gather_tile_oracle(CellularLightingCalculator& calculator, ClientTileSectorArray const& tiles,
                        MaterialDatabase const& materials, LiquidsDatabase const& liquids,
                        Vec3F const& environment, float underground) {
    auto region = calculator.calculation_region();
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        for (int y = region.y_min(); y < region.y_max(); ++y) {
            Vec2I position{x, y};
            if (y < 0 || y >= static_cast<int>(tiles.size()[1]) || !tiles.tile_loaded(position))
                continue;
            auto const& tile = tiles.tile(position);
            Vec3F emission;
            if (tile.foreground != EMPTY_MATERIAL_ID || tile.foregroundMod != NO_MOD_ID)
                emission += materials.radiant_light(tile.foreground, tile.foregroundMod);
            if (tile.liquid.liquid != EMPTY_LIQUID_ID && tile.liquid.level != 0.0f)
                emission += liquids.radiant_light(tile.liquid);
            if (tile.foregroundLightTransparent) {
                if (tile.background != EMPTY_MATERIAL_ID || tile.backgroundMod != NO_MOD_ID)
                    emission += materials.radiant_light(tile.background, tile.backgroundMod);
                if (tile.backgroundLightTransparent && y > underground)
                    emission += environment;
            }
            calculator.set_cell_index(calculator.base_index_for(position), emission,
                                      !tile.foregroundLightTransparent);
        }
    }
}

void check_wide_lighting_snapshot(GameTest& fixture, RectI const& query) {
    auto materials = fixture.root().content().get<MaterialDatabase>();
    ASSERT_TRUE(materials);
    auto liquids = fixture.root().content().get<LiquidsDatabase>();
    ASSERT_TRUE(liquids);
    auto assets = fixture.root().assets();
    ASSERT_TRUE(assets);
    auto parameters = (*assets)->json("/lighting.config:lighting");
    ASSERT_TRUE(parameters);
    auto workers = fixture.root().kernel().execution().workers();
    ASSERT_TRUE(workers);
    WorkerPool caller("Lighting wide snapshot caller");

    std::optional<MaterialId> radiantMaterial;
    auto names = (*materials)->material_names();
    std::ranges::sort(names);
    for (auto const& name : names) {
        auto id = (*materials)->material_id(name);
        ASSERT_TRUE(id);
        if ((*materials)->radiant_light(*id, NO_MOD_ID).max() > 0.0f) {
            radiantMaterial = *id;
            break;
        }
    }
    ASSERT_TRUE(radiantMaterial);
    std::optional<LiquidId> radiantLiquid;
    auto liquidNames = (*liquids)->liquid_names();
    std::ranges::sort(liquidNames);
    for (auto const& name : liquidNames) {
        auto id = (*liquids)->liquid_id(name);
        ASSERT_TRUE(id);
        if ((*liquids)->radiant_light(LiquidLevel{*id, 1.0f}).max() > 0.0f) {
            radiantLiquid = *id;
            break;
        }
    }
    ASSERT_TRUE(radiantLiquid);

    ClientTileSectorArray tiles({64, 64});
    tiles.load_default_sector({0, 0});
    tiles.load_default_sector({1, 0});
    tiles.load_default_sector({0, 1});
    // Sector (1, 1) stays unloaded in every repeated world image.
    ASSERT_TRUE(
        tiles.tile_eval(RectI(0, 0, 64, 64),
                        [&](Vec2I const& pos,
                            ClientTile& tile) -> std::expected<void, StarException> {
                            int key = pos[0] * 11 + pos[1] * 23;
                            tile.foreground = key % 17 == 0 ? *radiantMaterial : EMPTY_MATERIAL_ID;
                            tile.foregroundMod = NO_MOD_ID;
                            tile.background = key % 19 == 0 ? *radiantMaterial : EMPTY_MATERIAL_ID;
                            tile.backgroundMod = NO_MOD_ID;
                            tile.foregroundLightTransparent = pos[0] % 13 != 0 || pos[1] % 7 == 0;
                            tile.backgroundLightTransparent = key % 5 != 0;
                            tile.liquid = key % 7 == 0
                                              ? LiquidLevel{*radiantLiquid, (key % 5) * 0.25f}
                                              : LiquidLevel();
                            return {};
                        }));

    Vec3F environment{0.13f, 0.23f, 0.37f};
    for (bool monochrome : {false, true}) {
        CellularLightingCalculator oracle(monochrome);
        ASSERT_TRUE(oracle.set_parameters(*parameters));
        ASSERT_TRUE(oracle.begin(query));
        ASSERT_GE(oracle.calculation_region().width(), static_cast<int>(tiles.size()[0]));
        gather_tile_oracle(oracle, tiles, **materials, **liquids, environment, 13.0f);
        Lightmap expected;
        ASSERT_TRUE(oracle.calculate(expected));
        std::vector<float> snapshot(std::from_range, expected.span());
        ASSERT_TRUE(std::ranges::any_of(snapshot, [](float value) { return value > 0.0f; }));
        for (bool parallel : {false, true}) {
            SCOPED_TRACE(std::format("monochrome={} parallel={}", monochrome, parallel));
            CellularLightingCalculator actual(monochrome);
            ASSERT_TRUE(actual.set_parameters(*parameters));
            ASSERT_TRUE(actual.begin(query));
            ASSERT_TRUE(gather_client_lighting_tiles(actual, tiles,
                                                     parallel ? workers->get() : caller,
                                                     **materials, **liquids, environment, 13.0f));
            Lightmap output;
            ASSERT_TRUE(actual.calculate(output));
            ASSERT_EQ(output.size(), Vec2U(query.size()));
            ASSERT_EQ(output.span().size(), snapshot.size());
            ASSERT_EQ(std::memcmp(output.span().data(), snapshot.data(),
                                  output.span().size_bytes()),
                      0);
        }
    }
    ASSERT_TRUE(caller.finish());
}

Json scalar_tile_seed_config() {
    // Keep the six-cell border, but don't let propagation hide which tiles emit light.
    return JsonObject{{"spreadPasses", 0}, {"spreadMaxAir", 4},     {"spreadMaxObstacle", 1},
                      {"pointMaxAir", 6},  {"pointMaxObstacle", 2}, {"pointObstacleBoost", 0}};
}

std::expected<std::shared_ptr<Sky>, StarException> scalar_test_sky(Root& root) {
    SkyParameters parameters;
    parameters.skyColoring.set_right(Color::PALETTE_WHITE);
    return Sky::create(root, parameters, false);
}

}  // namespace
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
    reject("pointMaxObstacle", std::numeric_limits<double>::infinity());
    // Supply a runtime IEEE payload even in builds that assume finite FP operands.
    volatile std::uint64_t nanBits = 0x7ff8000000000001ull;
    Json nan = std::bit_cast<double>(std::uint64_t(nanBits));
    auto payload = nan.as<double>();
    ASSERT_TRUE(payload);
    ASSERT_EQ(std::bit_cast<std::uint64_t>(*payload), std::uint64_t(nanBits));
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

const GameTestRegistration CLIENT_LIGHTING_REUSED_OUTPUT(
    "ClientLighting", "ReusedOutputMatchesFreshCalculations", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto parameters = (*assets)->json("/lighting.config:lighting");
        ASSERT_TRUE(parameters);
        CellularLightingCalculator reused;
        Lightmap output;
        unsigned iteration = 0;
        for (bool monochrome : {false, true, false}) {
            for (auto size :
                 {Vec2I(17, 13), Vec2I(31, 19), Vec2I(4, 3), Vec2I(0, 0), Vec2I(17, 13)}) {
                RectI query(Vec2I(10, 20), Vec2I(10, 20) + size);
                CellularLightingCalculator fresh(monochrome);
                ASSERT_TRUE(fresh.begin(query, monochrome, *parameters, true));
                ASSERT_TRUE(reused.begin(query, monochrome, *parameters, true));
                auto populate = [&](CellularLightingCalculator& calculator) {
                    auto region = calculator.calculation_region();
                    for (int x = region.x_min(); x < region.x_max(); ++x)
                        for (int y = region.y_min(); y < region.y_max(); ++y) {
                            float value = ((x * 7 + y * 11 + iteration) % 17) * 0.125f;
                            calculator.set_cell_index(calculator.base_index_for({x, y}),
                                                      Vec3F(value, value * 0.6f, value * 0.2f),
                                                      (x + y) % 3 == 0);
                        }
                    add_boundary_lights(calculator, query);
                };
                populate(fresh);
                populate(reused);
                Lightmap expected;
                ASSERT_TRUE(fresh.calculate(expected));
                std::ranges::fill(output.span(), -100.0f);
                ASSERT_TRUE(reused.calculate(output));
                EXPECT_EQ(output.size(), Vec2U(size));
                EXPECT_TRUE(std::ranges::equal(output.span(), expected.span()));
                ++iteration;
            }
        }
    });

const GameTestRegistration CLIENT_LIGHTING_INCREMENTAL(
    "ClientLighting", "TiledReplayMatchesSerialAcrossMovesRemovalWrapAndInvalidation",
    [](GameTest& fixture) {
        Json config = JsonObject{{"spreadPasses", 2},      {"spreadMaxAir", 8},
                                 {"spreadMaxObstacle", 2}, {"pointMaxAir", 18},
                                 {"pointMaxObstacle", 4},  {"pointObstacleBoost", 0.25},
                                 {"brightnessLimit", 2.5}};
        auto dim = config.set("brightnessLimit", 0.375);
        ASSERT_TRUE(dim);
        WorldGeometry geometry(1024, 512);
        RectI query(960, 32, 1093, 125);
        auto const pixels = std::size_t(query.width()) * query.height();
        auto batches = fixture.root().simulation_batches().shared_world();
        CellularLightingCalculator::Cache cache;
        std::array<CellularLightingCalculator, 3> frames;
        std::array<Lightmap, 3> outputs;
        for (bool monochrome : {false, true}) {
            for (bool additive : {false, true}) {
                std::vector<LightSource> lights;
                for (int i = 0; i < 19; ++i) {
                    LightSource light{.position = {float((967 + 53 * i % 117) % 1024) + 0.5f,
                                                   float(39 + 31 * i % 80) + 0.375f},
                                      .color = {0.95f, 0.35f, 0.16f},
                                      .type = LightType::Point};
                    light.pointBeam = i % 2 ? 1.75f : 0;
                    light.beamAngle = 0.375f * i;
                    light.beamAmbience = 0.2f;
                    lights.push_back(light);
                }
                lights[0].position = {1023.75f, 81.5f};
                lights[1].position = {0.5f, 81.5f};
                lights[2].position = lights[1].position;
                lights[2].color = {0.125f, 0.7f, 0.3f};
                lights.back().type = LightType::PointAsSpread;
                Lightmap prior;
                for (int step = 0; step < 9; ++step) {
                    SCOPED_TRACE(
                        std::format("mono={} additive={} step={}", monochrome, additive, step));
                    if (step == 2)
                        lights[0].position = {0.25f, 81.5f};
                    if (step == 3)
                        lights.erase(lights.begin());
                    if (step == 4)
                        std::swap(lights[0], lights[1]);
                    if (step == 5)
                        lights[0].position = {48.5f, 119.5f};
                    auto& frame = frames[step % frames.size()];
                    auto& output = outputs[step % outputs.size()];
                    CellularLightingCalculator reference;
                    for (CellularLightingCalculator& calculator :
                         {std::ref(frame), std::ref(reference)}) {
                        ASSERT_TRUE(calculator.begin(query, monochrome, step == 8 ? *dim : config,
                                                     additive));
                        auto seed = [&](Vec2I pos, Vec3F value, bool solid) {
                            calculator.set_cell_index(calculator.base_index_for(pos), value, solid);
                        };
                        // Include a change only in the halo, and a blocker on
                        // the other side of a task boundary from lit pixels.
                        seed({959, 62}, {0.35f, 0.8f, 0.45f}, step >= 6);
                        for (int y = 50; y <= 74; ++y)
                            seed({1024, y}, {}, true);
                        calculator.add_spread_light({step >= 7 ? 999.5f : 995.5f, 63.5f},
                                                    {0.6f, 0.25f, 0.5f});
                        submit_client_lighting_sources(calculator, geometry, lights, additive);
                    }
                    Lightmap expected;
                    ASSERT_TRUE(reference.calculate(expected));
                    std::ranges::fill(output.span(), -1.0f);
                    auto result = frame.calculate(output, cache, batches);
                    ASSERT_TRUE(result) << result.error().what();
                    ASSERT_EQ(output.size(), expected.size());
                    EXPECT_EQ(std::memcmp(output.span().data(), expected.span().data(),
                                          expected.span().size_bytes()),
                              0);
                    if (step == 1) {
                        EXPECT_TRUE(result->reusedSpread);
                        EXPECT_EQ(result->updatedPixels, 0u);
                        EXPECT_EQ(result->partitions, 0u);
                    } else if (step >= 2 && step <= 5) {
                        EXPECT_TRUE(result->reusedSpread);
                        EXPECT_GT(result->updatedPixels, 0u);
                        EXPECT_LT(result->updatedPixels, pixels);
                        if (step != 4)
                            EXPECT_NE(std::memcmp(output.span().data(), prior.span().data(),
                                                  prior.span().size_bytes()),
                                      0);
                    } else {
                        EXPECT_FALSE(result->reusedSpread);
                        EXPECT_EQ(result->updatedPixels, pixels);
                        EXPECT_GT(result->partitions, 1u);
                    }
                    prior = output;
                }
            }
        }
    });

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

const GameTestRegistration CLIENT_LIGHTING_GATHER_MATCHES_TILE_SNAPSHOT(
    "ClientLighting", "GatherMatchesTileSnapshot", [](GameTest& fixture) {
        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials);
        auto liquids = fixture.root().content().get<LiquidsDatabase>();
        ASSERT_TRUE(liquids);
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto parameters = (*assets)->json("/lighting.config:lighting");
        ASSERT_TRUE(parameters);
        auto workers = fixture.root().kernel().execution().workers();
        ASSERT_TRUE(workers);
        WorkerPool caller("Lighting serial regression");

        auto names = (*materials)->material_names();
        std::ranges::sort(names);
        std::optional<MaterialId> radiantMaterial;
        for (auto const& name : names) {
            auto id = (*materials)->material_id(name);
            ASSERT_TRUE(id);
            if ((*materials)->radiant_light(*id, NO_MOD_ID).max() > 0.0f) {
                radiantMaterial = *id;
                break;
            }
        }
        ASSERT_TRUE(radiantMaterial);
        auto liquidNames = (*liquids)->liquid_names();
        std::ranges::sort(liquidNames);
        std::optional<LiquidId> radiantLiquid;
        for (auto const& name : liquidNames) {
            auto id = (*liquids)->liquid_id(name);
            ASSERT_TRUE(id);
            if ((*liquids)->radiant_light(LiquidLevel{*id, 1.0f}).max() > 0.0f) {
                radiantLiquid = *id;
                break;
            }
        }
        ASSERT_TRUE(radiantLiquid);
        std::optional<ModId> radiantMod;
        auto modNames = (*materials)->mod_names();
        std::ranges::sort(modNames);
        for (auto const& name : modNames) {
            auto id = (*materials)->mod_id(name);
            ASSERT_TRUE(id);
            if ((*materials)->radiant_light(EMPTY_MATERIAL_ID, *id).max() > 0.0f) {
                radiantMod = *id;
                break;
            }
        }
        ASSERT_TRUE(radiantMod);

        // Column traversal represents at most one wrap. The real configured border
        // must fit within the world; a whole-world query intentionally collapses its
        // x coordinates and is not an unwrapped calculator snapshot.
        CellularLightingCalculator regionProbe;
        ASSERT_TRUE(regionProbe.set_parameters(*parameters));
        ASSERT_TRUE(regionProbe.begin(RectI(-8, -4, 48, 40)));
        unsigned worldWidth = static_cast<unsigned>(regionProbe.calculation_region().width()) + 32;
        ClientTileSectorArray tiles({worldWidth, 96});
        auto sectors = tiles.valid_sectors_for(RectI(0, 0, static_cast<int>(worldWidth), 96));
        ASSERT_TRUE(sectors);
        for (auto const& sector : *sectors) {
            if (sector != ClientTileSectorArray::Sector{1, 1})
                tiles.load_default_sector(sector);
        }
        ASSERT_TRUE(
            tiles.tile_eval(RectI(0, 0, static_cast<int>(worldWidth), 96),
                            [&](Vec2I const& pos,
                                ClientTile& tile) -> std::expected<void, StarException> {
                                int key = pos[0] * 11 + pos[1] * 23;
                                tile.foreground =
                                    key % 17 == 0 ? *radiantMaterial : EMPTY_MATERIAL_ID;
                                tile.foregroundMod = key % 29 == 0 ? *radiantMod : NO_MOD_ID;
                                tile.background =
                                    key % 19 == 0 ? *radiantMaterial : EMPTY_MATERIAL_ID;
                                tile.backgroundMod = key % 31 == 0 ? *radiantMod : NO_MOD_ID;
                                tile.foregroundLightTransparent =
                                    pos[0] % 13 != 0 || pos[1] % 7 == 0;
                                tile.backgroundLightTransparent = key % 5 != 0;
                                tile.liquid = key % 7 == 0
                                                  ? LiquidLevel{*radiantLiquid, (key % 5) * 0.25f}
                                                  : LiquidLevel();
                                return {};
                            }));

        Vec3F environment{0.13f, 0.23f, 0.37f};
        for (bool monochrome : {false, true}) {
            for (RectI query :
                 {RectI(-8, -4, 48, 40), RectI(static_cast<int>(worldWidth) - 36, 67,
                                               static_cast<int>(worldWidth) + 8, 101)}) {
                for (bool additive : {false, true}) {
                    auto config = parameters->set("pointAdditive", additive);
                    ASSERT_TRUE(config);
                    CellularLightingCalculator oracle(monochrome);
                    ASSERT_TRUE(oracle.set_parameters(*config));
                    ASSERT_TRUE(oracle.begin(query));
                    ASSERT_LT(oracle.calculation_region().width(), static_cast<int>(worldWidth));
                    gather_tile_oracle(oracle, tiles, **materials, **liquids, environment, 13.0f);
                    add_boundary_lights(oracle, query);
                    Lightmap expected;
                    ASSERT_TRUE(oracle.calculate(expected));
                    std::vector<float> snapshot(std::from_range, expected.span());
                    for (bool parallel : {false, true}) {
                        CellularLightingCalculator actual(monochrome);
                        ASSERT_TRUE(actual.set_parameters(*config));
                        ASSERT_TRUE(actual.begin(query));
                        ASSERT_TRUE(gather_client_lighting_tiles(actual, tiles,
                                                                 parallel ? workers->get() : caller,
                                                                 **materials, **liquids,
                                                                 environment, 13.0f));
                        add_boundary_lights(actual, query);
                        Lightmap output;
                        ASSERT_TRUE(actual.calculate(output));
                        EXPECT_EQ(output.size(), Vec2U(query.size()));
                        ASSERT_EQ(output.span().size(), snapshot.size());
                        EXPECT_EQ(std::memcmp(output.span().data(), snapshot.data(),
                                              output.span().size_bytes()),
                                  0);
                    }
                }
            }
        }
        ASSERT_TRUE(caller.finish());
    });

const GameTestRegistration CLIENT_LIGHTING_BEGIN_CLEARS_PREVIOUS_SNAPSHOT(
    "ClientLighting", "BeginClearsPreviousSnapshot", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto parameters = (*assets)->json("/lighting.config:lighting");
        ASSERT_TRUE(parameters);
        CellularLightingCalculator calculator;
        ASSERT_TRUE(calculator.set_parameters(*parameters));
        RectI query(10, 20, 27, 33);
        for (bool monochrome : {false, true, false}) {
            ASSERT_TRUE(calculator.begin(query, monochrome, *parameters, true));
            auto region = calculator.calculation_region();
            for (int x = region.x_min(); x < region.x_max(); ++x) {
                for (int y = region.y_min(); y < region.y_max(); ++y)
                    calculator.set_cell_index(calculator.base_index_for({x, y}), {0.3f, 0.5f, 0.7f},
                                              (x + y) % 3 == 0);
            }
            add_boundary_lights(calculator, query);
            Lightmap lit;
            ASSERT_TRUE(calculator.calculate(lit));
            EXPECT_TRUE(std::ranges::any_of(lit.span(), [](float value) { return value > 0.0f; }));
            ASSERT_TRUE(calculator.begin(query));
            Lightmap dark;
            ASSERT_TRUE(calculator.calculate(dark));
            EXPECT_EQ(dark.size(), Vec2U(query.size()));
            EXPECT_TRUE(
                std::ranges::all_of(dark.span(), [](float value) { return value == 0.0f; }));
        }
    });

const GameTestRegistration CLIENT_LIGHTING_WIDE_ACROSS_SEAM(
    "ClientLightingWideSnapshot", "AcrossSeam",
    [](GameTest& fixture) { check_wide_lighting_snapshot(fixture, RectI(-19, -5, 45, 47)); });

const GameTestRegistration CLIENT_LIGHTING_WIDE_NEGATIVE_ORIGIN(
    "ClientLightingWideSnapshot", "SeveralWrapsNegativeOrigin",
    [](GameTest& fixture) { check_wide_lighting_snapshot(fixture, RectI(-173, 11, 97, 67)); });

const GameTestRegistration CLIENT_LIGHTING_WIDE_POSITIVE_ORIGIN(
    "ClientLightingWideSnapshot", "SeveralWrapsPositiveOrigin",
    [](GameTest& fixture) { check_wide_lighting_snapshot(fixture, RectI(139, 31, 299, 91)); });

const GameTestRegistration WORLD_SCALAR_SKY_LIGHT(
    "WorldScalarLighting", "SkyUsesEachLoadedRowAboveUnderground", [](GameTest& fixture) {
        constexpr int SECTOR_SIZE = WORLD_SECTOR_SIZE;
        constexpr int HEIGHT = 2 * SECTOR_SIZE - 3;
        constexpr int UNDERGROUND = 16;
        Vec2U const size{3 * SECTOR_SIZE, HEIGHT};
        auto& root = fixture.root();
        auto world = WorldTemplate::create(root, size);
        ASSERT_TRUE(world) << world.error().what();
        auto parameters = std::make_shared<FloatingDungeonWorldParameters>();
        parameters->worldSize = size;
        parameters->dungeonUndergroundLevel = UNDERGROUND;
        ASSERT_TRUE((*world)->set_world_parameters(std::move(parameters)));
        auto sky = scalar_test_sky(root);
        ASSERT_TRUE(sky) << sky.error().what();

        ServerTile air;
        air.foreground = air.background = EMPTY_MATERIAL_ID;
        auto tiles = std::make_shared<ServerTileSectorArray>(size, air);
        tiles->load_default_sector({1, 0});
        tiles->load_default_sector({1, 1});
        auto entities = std::make_shared<EntityMap>(size, 1, 100);
        WorldGeometry const geometry(size);
        CellularLightIntensityCalculator lighting;
        ASSERT_TRUE(lighting.set_parameters(scalar_tile_seed_config()));

        constexpr float X = SECTOR_SIZE + 16.5f;
        constexpr float INTERIOR_Y = UNDERGROUND + 8.5f;
        auto check = [&](Vec2F position, float expected) {
            SCOPED_TRACE(std::format("x={} y={}", position[0], position[1]));
            auto actual = world_impl::light_level(root.content().capture(), tiles, entities,
                                                  geometry, *world, *sky, lighting, position);
            ASSERT_TRUE(actual) << actual.error().what();
            EXPECT_EQ(*actual, expected);
        };
        check({X, UNDERGROUND - 0.5f}, 0.0f);  // Center of the row below the threshold.
        check({X, UNDERGROUND + 0.5f}, 0.0f);  // The tile row equal to the threshold is dark.
        check({X, UNDERGROUND + 1.0f}, 0.5f);
        check({X, UNDERGROUND + 1.5f}, 1.0f);
        check({X, INTERIOR_Y}, 1.0f);  // The whole calculation window is loaded and above it.
        check({2 * SECTOR_SIZE, INTERIOR_Y}, 0.5f);  // Between a loaded and an unloaded column.
        check({2 * SECTOR_SIZE + 0.5f, INTERIOR_Y}, 0.0f);
        check({X, HEIGHT - 0.25f}, 0.75f);  // The partially loaded top sector ends at HEIGHT.
        check({X, HEIGHT}, 0.0f);
        check({X, -0.25f}, 0.0f);
    });

const GameTestRegistration WORLD_SCALAR_REPEATED_TILES(
    "WorldScalarLighting", "SeveralWrapsMatchUnrolledTiles", [](GameTest& fixture) {
        constexpr int NARROW_WIDTH = 5;
        constexpr int UNROLLED_OFFSET = 6 * NARROW_WIDTH;
        Vec2U const narrowSize{NARROW_WIDTH, WORLD_SECTOR_SIZE};
        Vec2U const unrolledSize{2 * WORLD_SECTOR_SIZE, WORLD_SECTOR_SIZE};
        auto& root = fixture.root();
        auto narrow = WorldTemplate::create(root, narrowSize);
        ASSERT_TRUE(narrow) << narrow.error().what();
        auto unrolled = WorldTemplate::create(root, unrolledSize);
        ASSERT_TRUE(unrolled) << unrolled.error().what();
        auto sky = scalar_test_sky(root);
        ASSERT_TRUE(sky) << sky.error().what();

        auto narrowTiles = std::make_shared<ClientTileSectorArray>(narrowSize);
        narrowTiles->load_default_sector({0, 0});
        auto unrolledTiles = std::make_shared<ClientTileSectorArray>(unrolledSize);
        unrolledTiles->load_default_sector({0, 0});
        unrolledTiles->load_default_sector({1, 0});
        for (auto const& tiles : {narrowTiles, unrolledTiles}) {
            ASSERT_TRUE(tiles->tile_eval(RectI::with_size({}, Vec2I(tiles->size())),
                                         [](Vec2I const& pos, ClientTile& tile)
                                             -> std::expected<void, StarException> {
                                             tile.foreground = EMPTY_MATERIAL_ID;
                                             tile.background = pos[0] % NARROW_WIDTH == 0
                                                                   ? EMPTY_MATERIAL_ID
                                                                   : STRUCTURE_MATERIAL_ID;
                                             return {};
                                         }));
        }
        auto narrowEntities = std::make_shared<EntityMap>(narrowSize, 1, 100);
        auto unrolledEntities = std::make_shared<EntityMap>(unrolledSize, 1, 100);
        WorldGeometry const narrowGeometry(narrowSize);
        WorldGeometry const unrolledGeometry(unrolledSize);
        CellularLightIntensityCalculator lighting;
        ASSERT_TRUE(lighting.set_parameters(scalar_tile_seed_config()));

        for (auto [x, expected] : {std::pair{0.25f, 0.75f}, std::pair{4.75f, 0.25f}}) {
            Vec2F const position{x, 12.5f};
            ASSERT_TRUE(lighting.begin(position));
            auto region = lighting.calculation_region();
            ASSERT_GT(region.width(), 2 * NARROW_WIDTH);
            // The old canonical path writes [0, width), so keep it in bounds even
            // though it omits the repeated columns used by these seam samples.
            ASSERT_LT(region.x_min(), 0);
            ASSERT_GE(region.x_max(), NARROW_WIDTH);

            auto reference =
                world_impl::light_level(root.content().capture(), unrolledTiles, unrolledEntities,
                                        unrolledGeometry, *unrolled, *sky, lighting,
                                        position + Vec2F{UNROLLED_OFFSET, 0});
            ASSERT_TRUE(reference) << reference.error().what();
            ASSERT_EQ(*reference, expected);
            for (int wrap : {-1, 0, 1}) {
                SCOPED_TRACE(std::format("x={} wrap={}", x, wrap));
                auto actual =
                    world_impl::light_level(root.content().capture(), narrowTiles, narrowEntities,
                                            narrowGeometry, *narrow, *sky, lighting,
                                            position +
                                                Vec2F{static_cast<float>(wrap * NARROW_WIDTH), 0});
                ASSERT_TRUE(actual) << actual.error().what();
                EXPECT_EQ(*actual, *reference);
            }
        }
    });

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

namespace {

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

}  // namespace

TEST(CellularLightArray, BoundaryPointRaysIgnoreOnlyExteriorCoverage) {
    check_boundary_obstacle_coverage<ScalarLightTraits>();
    check_boundary_obstacle_coverage<ColoredLightTraits>();
}

TEST(CellularLightArray, ExactCenterAlwaysAddsAndBeamThresholdDependsOnTraits) {
    check_point_center_and_beam<ScalarLightTraits>();
    check_point_center_and_beam<ColoredLightTraits>();
}

namespace {

class PreviewLightingEntity : public Entity {
public:
    explicit PreviewLightingEntity(Root& root) : Entity(root) {}
    EntityType entity_type() const override {
        return EntityType::Stagehand;
    }
    Vec2F position() const override {
        return {0, 6};
    }
    RectF meta_bound_box() const override {
        return RectF(-2, 0, 3, 1);
    }
    ClientEntityMode client_entity_mode() const override {
        return ClientEntityMode::ClientMasterAllowed;
    }
    std::expected<void, StarException> init(World& world, EntityId id, EntityMode) override {
        return Entity::init(world, id, EntityMode::Slave);
    }
    std::expected<void, StarException> render(RenderCallback& renderer) override {
        if (preview)
            return renderer.add_tile_preview(*preview);
        return {};
    }
    std::optional<PreviewTile> preview;
};

}  // namespace

const GameTestRegistration CLIENT_LIGHTING_FRAME_HANDOFF(
    "ClientLightingWorld", "OneShotAndLatestPublishWithOwnedInputsAndRetireOnWorldStop",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = fixture.root_settings();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto owned = Root::create(std::move(settings));
        ASSERT_TRUE(owned) << owned.error().what();
        auto& root = **owned;
        auto input = Input::create(root);
        ASSERT_TRUE(input) << input.error().what();
        auto universe = UniverseClient::create(root, {}, {}, *directory);
        ASSERT_TRUE(universe) << universe.error().what();
        auto callbacks = lua_bindings::make_input_callbacks(**input);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE((*universe)->set_lua_callbacks("input", *callbacks));
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        ASSERT_TRUE((*player)->finalize_creation());
        auto uuid = (*player)->uuid();
        ASSERT_TRUE(uuid) << uuid.error().what();
        auto context =
            ClientContext::create(root.logger(), Uuid::nil(), *uuid, MIN_CLIENT_CONNECTION_ID, {});
        ASSERT_TRUE(context) << context.error().what();
        (*player)->set_client_context(*context);
        auto client = WorldClient::create(root, *player, (*universe)->lua_root(), **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto& world = **client;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });

        auto startWorld = [&](WorldClient& target,
                              Vec2U size) -> std::expected<void, StarException> {
            auto worldTemplate = WorldTemplate::create(root, size);
            if (!worldTemplate)
                return std::unexpected(std::move(worldTemplate.error()));
            auto templateData = (*worldTemplate)->store();
            if (!templateData)
                return std::unexpected(std::move(templateData.error()));
            auto sky = Sky::create(root, (*worldTemplate)->sky_parameters(), false);
            if (!sky)
                return std::unexpected(std::move(sky.error()));
            auto skyUpdate = (*sky)->write_update();
            if (!skyUpdate)
                return std::unexpected(std::move(skyUpdate.error()));
            auto start = std::make_shared<WorldStartPacket>();
            start->clientId = MIN_CLIENT_CONNECTION_ID;
            start->templateData = std::move(*templateData);
            start->skyData = std::move(skyUpdate->first);
            start->playerStart = start->playerRespawn = {64, 64};
            start->respawnInWorld = true;
            start->worldProperties = JsonObject{};
            auto received = target.handle_incoming_packets({start});
            if (!received)
                return std::unexpected(std::move(received.error()));
            return {};
        };
        auto started = startWorld(world, {512, 384});
        ASSERT_TRUE(started) << started.error().what();
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE((*configuration)->set("monochromeLighting", false));

        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto materialNames = (*materials)->material_names();
        std::ranges::sort(materialNames);
        std::optional<MaterialId> radiant;
        for (auto const& name : materialNames) {
            auto id = (*materials)->material_id(name);
            ASSERT_TRUE(id) << id.error().what();
            auto rgb = (*materials)->radiant_light(*id, NO_MOD_ID);
            if (rgb.max() > rgb.min()) {
                radiant = *id;
                break;
            }
        }
        ASSERT_TRUE(radiant);
        auto marker = std::make_shared<TileArrayUpdatePacket>();
        marker->min = {511, 6};
        NetTile lit;
        lit.foreground = *radiant;
        ASSERT_TRUE(marker->array.set_size({1, 1}, lit));
        ASSERT_TRUE(world.handle_incoming_packets({marker}));

        WorldRenderData display;
        auto render = [&](RectI window) {
            world.set_client_window(window);
            auto rendered = world.render(display, 0, std::nullopt, PresentationContext());
            if (!rendered)
                ADD_FAILURE() << rendered.error().what();
            return rendered.has_value();
        };
        auto take = [&] { return world.wait_for_lighting(std::ref(display)); };
        auto awaitOrigin = [&](RectI window, bool allowOlder) {
            auto const expected = window.padded(1);
            auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            do {
                auto fresh = take();
                ASSERT_TRUE(fresh) << fresh.error().what();
                if (*fresh) {
                    if (display.lightMinPosition == expected.min()) {
                        EXPECT_EQ(display.lightMap.size(), Vec2U(expected.size()));
                        return;
                    }
                    ASSERT_TRUE(allowOlder) << "Unexpected origin: " << display.lightMinPosition[0]
                                            << ',' << display.lightMinPosition[1];
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < deadline);
            FAIL() << "The submitted light map did not publish at " << expected.x_min() << ','
                   << expected.y_min();
        };
        RectI const seam(-4, 3, 8, 12);
        RectI const wide(0, 0, 384, 256);
        ASSERT_TRUE(render(seam));  // Capture synchronous reference pixels through the same path.
        ASSERT_EQ(take(), true);
        ASSERT_EQ(display.lightMinPosition, seam.padded(1).min());
        auto index = Vec2I(-1, 6) - display.lightMinPosition;
        auto color = display.lightMap.get(index[0], index[1]);
        ASSERT_TRUE(color) << color.error().what();
        ASSERT_GT(color->max(), color->min());
        std::vector<float> reference(std::from_range, display.lightMap.span());
        ASSERT_TRUE(display.lightMapRevision);
        auto const originalRevision = *display.lightMapRevision;
        EXPECT_EQ(take(), false);
        EXPECT_EQ(display.lightMapRevision, originalRevision);

        auto preview = std::make_shared<PreviewLightingEntity>(root);
        ASSERT_TRUE(world.add_entity(preview));
        constexpr Vec3B PREVIEW_COLOR{69, 142, 203};
        for (Vec2I site : {marker->min, Vec2I(2, 6)}) {
            preview->preview.emplace(site, true, PREVIEW_COLOR, true);
            preview->preview->liqId = 1;
            // The owner builds a new scene but has not exchanged the currently displayed base.
            ASSERT_TRUE(render(seam));
            EXPECT_EQ(display.lightMapRevision, originalRevision);
            ASSERT_EQ(display.lightPreviews.size(), 1u);
            EXPECT_EQ(display.lightPreviews.front(), (LightmapPreview{site, PREVIEW_COLOR, 1}));
            auto local =
                Vec2I(world.geometry().pdiff(site.x(), seam.x_min()), site.y() - seam.y_min());
            auto const& tile = display.tiles(local.x(), local.y());
            EXPECT_EQ(tile.liquidId, 1);
            EXPECT_EQ(tile.liquidLevel, 255);
            EXPECT_TRUE(std::ranges::equal(display.lightMap.span(), reference));
        }
        preview->preview.reset();
        ASSERT_TRUE(render(seam));
        EXPECT_TRUE(display.lightPreviews.empty());
        EXPECT_EQ(display.lightMapRevision, originalRevision);
        EXPECT_TRUE(std::ranges::equal(display.lightMap.span(), reference));
        ASSERT_EQ(take(), true);

        world.set_async_lighting(true);
        // The client takes exactly once before painting. A late first result must
        // not expose the unlit tiles, even when the recycled display has old pixels.
        auto firstLitFrame = [&](RectI window) {
            ASSERT_TRUE(render(window));
            ASSERT_EQ(take(), true);
            ASSERT_TRUE(display.lightMapRevision);
            EXPECT_EQ(display.lightMinPosition, window.padded(1).min());
            EXPECT_EQ(display.lightMap.size(), Vec2U(window.padded(1).size()));
        };
        RectI const first(48, 52, 60, 66);
        ASSERT_NO_FATAL_FAILURE(firstLitFrame(wide));
        auto const wideRevision = display.lightMapRevision;
        world.reset_presentation();
        ASSERT_EQ(take(), false);
        EXPECT_EQ(display.lightMapRevision, wideRevision);
        ASSERT_TRUE(render(first));
        ASSERT_NO_FATAL_FAILURE(awaitOrigin(first, false));
        ASSERT_EQ(take(), false);

        ASSERT_TRUE(render(wide));
        for (int x : {70, 80, 90})
            ASSERT_TRUE(render(RectI(x, 50, x + 8, 58)));
        ASSERT_TRUE(render(seam));

        // Mutate the live inputs immediately, without submitting again. Neither
        // the tile state nor the lighting mode may affect the queued snapshot.
        auto removeMarker = std::make_shared<TileUpdatePacket>();
        removeMarker->position = marker->min;
        removeMarker->tile.foreground = EMPTY_MATERIAL_ID;
        ASSERT_TRUE(world.handle_incoming_packets({removeMarker}));
        ASSERT_TRUE((*configuration)->set("monochromeLighting", true));
        ASSERT_NO_FATAL_FAILURE(awaitOrigin(seam, true));
        EXPECT_TRUE(std::ranges::equal(display.lightMap.span(), reference));
        EXPECT_EQ(take(), false);
        ASSERT_TRUE(display.lightMapRevision);
        auto const stoppedGeneration = display.lightMapRevision->generation;

        auto emptyStructure = WorldStructure{}.store();
        ASSERT_TRUE(emptyStructure);
        auto overlay = JsonObject{{"min", JsonArray{18, 23}},
                                  {"image", "/assetmissing.png"},
                                  {"fullbright", true}};
        auto firstStructure = emptyStructure->set("backgroundOverlays", JsonArray{overlay});
        ASSERT_TRUE(firstStructure);
        ASSERT_TRUE(world.handle_incoming_packets(
            {std::make_shared<CentralStructureUpdatePacket>(std::move(*firstStructure))}));
        ASSERT_TRUE(render(wide));
        ASSERT_TRUE(render(first));
        ASSERT_EQ(display.backgroundOverlays.size(), 1u);
        ASSERT_TRUE(world.handle_incoming_packets({std::make_shared<WorldStopPacket>("lighting")}));
        ASSERT_FALSE(world.in_world());
        // A painter could run immediately after Stop, before any replacement is prepared.
        ASSERT_TRUE(render(first));
        EXPECT_FALSE(display.lightMapRevision);
        EXPECT_EQ(take(), false);
        auto restarted = startWorld(world, {256, 192});
        ASSERT_TRUE(restarted) << restarted.error().what();
        EXPECT_EQ(take(), false);
        EXPECT_FALSE(display.lightMapRevision);
        RectI const next(18, 23, 31, 39);
        ASSERT_NO_FATAL_FAILURE(firstLitFrame(next));
        EXPECT_TRUE(display.backgroundOverlays.empty());
        EXPECT_EQ(take(), false);
        EXPECT_NE(display.lightMapRevision->generation, stoppedGeneration);
        auto nextStructure = emptyStructure->set("foregroundOverlays", JsonArray{overlay});
        ASSERT_TRUE(nextStructure);
        ASSERT_TRUE(world.handle_incoming_packets(
            {std::make_shared<CentralStructureUpdatePacket>(std::move(*nextStructure))}));
        ASSERT_TRUE(render(next));
        EXPECT_TRUE(display.backgroundOverlays.empty());
        EXPECT_EQ(display.foregroundOverlays.size(), 1u);

        ASSERT_TRUE(render(wide));  // Any already queued normal map is retired on fullbright.
        world.set_full_bright(true);
        ASSERT_TRUE(render(next));
        EXPECT_TRUE(display.isFullbright);
        EXPECT_FALSE(display.lightMapRevision);
        EXPECT_EQ(take(), false);
        world.set_full_bright(false);
        EXPECT_EQ(take(), false);  // No lighting may reappear before a new submission.
        ASSERT_NO_FATAL_FAILURE(firstLitFrame(next));
        EXPECT_FALSE(display.isFullbright);

        // Retire async work on a mode change and publish synchronously again.
        ASSERT_TRUE(render(wide));
        world.set_async_lighting(false);
        EXPECT_EQ(take(), false);
        ASSERT_TRUE(render(first));
        ASSERT_EQ(take(), true);
        EXPECT_EQ(display.lightMinPosition, first.padded(1).min());
        EXPECT_EQ(take(), false);

        // The actual render path must report bad owner-side settings even in
        // async mode, without relying on a later render or map poll.
        world.set_async_lighting(true);
        ASSERT_TRUE((*configuration)->set("monochromeLighting", "invalid"));
        auto invalid = world.render(display, 0, std::nullopt, PresentationContext());
        EXPECT_FALSE(invalid);
        ASSERT_TRUE((*configuration)->set("monochromeLighting", false));
        ASSERT_TRUE(render(first));
        ASSERT_NO_FATAL_FAILURE(awaitOrigin(first, false));
        ASSERT_TRUE(display.lightMapRevision);
        auto prior = root.content().capture();
        auto const previous = display.lightMapRevision->generation;
        ASSERT_TRUE(render(wide));
        ASSERT_TRUE(root.hot_reload());
        // The old map may already be complete or still propagating. Neither
        // it nor the last displayed revision may survive into the new frame.
        EXPECT_EQ(take(), false);
        EXPECT_FALSE(display.lightMapRevision);
        ASSERT_NO_FATAL_FAILURE(firstLitFrame(first));
        EXPECT_NE(display.lightMapRevision->generation, previous);
        auto const oldClientGeneration = display.lightMapRevision->generation;
        ASSERT_TRUE(world.close());
        auto replacement = WorldClient::create(root, *player, (*universe)->lua_root(), **universe);
        ASSERT_TRUE(replacement) << replacement.error().what();
        auto closeReplacement = make_scope_exit([&] { EXPECT_TRUE((*replacement)->close()); });
        ASSERT_TRUE(startWorld(**replacement, {256, 192}));
        EXPECT_EQ((*replacement)->wait_for_lighting(std::ref(display)), false);
        EXPECT_FALSE(display.lightMapRevision);
        (*replacement)->set_client_window(first);
        ASSERT_TRUE((*replacement)->render(display, 0, std::nullopt, PresentationContext()));
        ASSERT_EQ((*replacement)->wait_for_lighting(std::ref(display)), true);
        ASSERT_TRUE(display.lightMapRevision);
        EXPECT_NE(display.lightMapRevision->generation, oldClientGeneration);
        EXPECT_EQ(display.lightMinPosition, first.padded(1).min());

        // Even a completed synchronous map sampled under a retained binding
        // cannot leak out when the caller returns to the current publication.
        {
            auto binding = prior.bind();
            ASSERT_TRUE((*replacement)->render(display, 0, std::nullopt, PresentationContext()));
        }
        EXPECT_EQ((*replacement)->wait_for_lighting(std::ref(display)), false);
        EXPECT_FALSE(display.lightMapRevision);
    });
