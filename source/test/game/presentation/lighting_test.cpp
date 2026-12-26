#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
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
import star.test_lighting;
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
import star.random;
import star.rect;
import star.root;
import star.test_universe;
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

void check_wide_lighting_snapshots(GameTest& fixture) {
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
    auto check = [&](RectI const& query, bool monochrome) {
        SCOPED_TRACE(
            std::format("origin=({}, {}) monochrome={}", query.x_min(), query.y_min(), monochrome));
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
            SCOPED_TRACE(std::format("parallel={}", parallel));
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
    };
    for (auto const& query :
         {RectI(-19, -5, 45, 47), RectI(-173, 11, 97, 67), RectI(139, 31, 299, 91)}) {
        for (bool monochrome : {false, true})
            check(query, monochrome);
    }
    ASSERT_TRUE(caller.finish());
}

std::expected<std::shared_ptr<Sky>, StarException> scalar_test_sky(Root& root) {
    SkyParameters parameters;
    parameters.skyColoring.set_right(Color::PALETTE_WHITE);
    return Sky::create(root, parameters, false);
}

}  // namespace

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
        auto extended = config.set("pointMaxValue", 2);
        ASSERT_TRUE(extended);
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
                for (int step = 0; step < 10; ++step) {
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
                    if (step == 9)
                        lights[0].color = {4, 2, 1};
                    auto& frame = frames[step % frames.size()];
                    auto& output = outputs[step % outputs.size()];
                    CellularLightingCalculator reference;
                    for (CellularLightingCalculator& calculator :
                         {std::ref(frame), std::ref(reference)}) {
                        auto const& settings = step == 9 ? *extended : step == 8 ? *dim : config;
                        ASSERT_TRUE(calculator.begin(query, monochrome, settings, additive));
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

const GameTestRegistration
    CLIENT_LIGHTING_WIDE_SNAPSHOTS("ClientLightingWideSnapshot",
                                   "AcrossSeamAndMultipleWrapsFromEitherOrigin",
                                   check_wide_lighting_snapshots);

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
    std::expected<void, StarException> render_light_sources(RenderCallback& renderer) override {
        if (!pose)
            return {};
        renderer.track_light_pose(pose);
        return renderer.add_light_source({.position = position(), .color = {1, 0, 0}});
    }
    std::uint64_t pose = 0;
    std::optional<PreviewTile> preview;
};

}  // namespace

const GameTestRegistration CLIENT_LIGHTING_FRAME_HANDOFF(
    "ClientLightingWorld", "OneShotAndLatestPublishWithOwnedInputsAndRetireOnWorldStop",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = private_root_settings(fixture.root_settings(), *directory);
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
        auto player = create_test_player(root);
        ASSERT_TRUE(player) << player.error().what();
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

        // A valid old map is not sufficient across a held-light pose change.
        // Supersede a pending job, then simulate the light disappearing.
        preview->pose = 1;
        ASSERT_NO_FATAL_FAILURE(firstLitFrame(seam));
        ASSERT_TRUE(render(wide));
        preview->pose = 2;
        ASSERT_NO_FATAL_FAILURE(firstLitFrame(first));
        preview->pose = 0;
        ASSERT_NO_FATAL_FAILURE(firstLitFrame(seam));
        EXPECT_TRUE(std::ranges::equal(display.lightMap.span(), reference));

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
