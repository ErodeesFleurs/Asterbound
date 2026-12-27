import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.cellular_liquid;
import star.collision_block;
import star.compression;
import star.data_stream;
import star.data_stream_devices;
import star.dungeon_generator;
import star.either;
import star.format;
import star.file;
import star.game_test;
import star.generation_profile;
import star.test_liquid_basin;
import star.io_device;
import star.liquids_database;
import star.json;
import star.logging;
import star.image_metadata_database;
import star.material_database;
import star.rect;
import star.root;
import star.vector;
import star.versioning_database;
import star.string;
import star.liquid_types;
import star.color;
import star.entity_splash;
import star.list;
import star.particle;
import star.particle_database;
import star.random;
import star.world_server;
import star.biome;
import star.game_types;
import star.material_types;
import star.world_generation;
import star.world_layout;
import star.world_storage;
import star.world_services;
import star.world_template;
import star.world_tiles;
import star.lua;
import star.lua_root;
import star.world_impl;
import star.world_lua_bindings;
import star.execution;
import star.world_pressure;
import star.worker_pool;
import star.simulation_batches;
#include "gtest/gtest.h"

using namespace Star;

namespace {
struct CaveLiquidFixture {
    WorldServer& world;
    WorldStorage& storage;
    WorldGenerator& generator;
    MaterialId wall;
    MaterialId biomeBlock;
    LiquidId water;

    std::expected<void, StarException> set_layout(float density, bool enclose = true) {
        Biome biome;
        biome.mainBlock = biomeBlock;
        auto encodedBiome = biome.to_json();
        if (!encodedBiome)
            return std::unexpected(std::move(encodedBiome.error()));

        WorldRegion region;
        region.blockBiomeIndex = region.environmentBiomeIndex = 1;
        region.regionLiquids = {.caveLiquid = water,
                                .caveLiquidSeedDensity = density,
                                .oceanLiquid = EMPTY_LIQUID_ID,
                                .oceanLiquidLevel = 0,
                                .encloseLiquids = enclose,
                                .fillMicrodungeons = false};
        auto const size = storage.tile_array()->size();
        auto layout =
            WorldLayout::create(world.root(),
                                JsonObject{{"worldSize", JsonArray{size.x(), size.y()}},
                                           {"biomes", JsonArray{std::move(*encodedBiome)}},
                                           {"terrainSelectors", JsonArray{}},
                                           {"layers",
                                            JsonArray{JsonObject{{"yStart", 0},
                                                                 {"boundaries", JsonArray{}},
                                                                 {"cells",
                                                                  JsonArray{region.to_json()}}}}},
                                           {"regionBlending", 1},
                                           {"playerStartSearchRegions", JsonArray{}}});
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        world.world_template()->set_world_layout(std::move(*layout));
        return {};
    }

    ServerTile& tile(Vec2I const& position) {
        return storage.tile_array()->modify_tile(position).value().get();
    }

    void clear_foreground(std::initializer_list<Vec2I> positions) {
        for (auto const& position : positions)
            tile(position).foreground = EMPTY_MATERIAL_ID;
    }

    std::expected<void, StarException> generate(WorldStorage::Sector sector) {
        return generator.generate_sector_level(storage, sector, SectorGenerationLevel::CaveLiquid);
    }

    void expect_tile(Vec2I const& position, float pressure, MaterialId background) {
        SCOPED_TRACE(std::format("tile ({}, {})", position.x(), position.y()));
        auto const& result = tile(position);
        EXPECT_EQ(result.liquid.liquid, pressure > 0 ? water : EMPTY_LIQUID_ID);
        EXPECT_EQ(result.liquid.level, pressure > 0 ? 1.0f : 0.0f);
        EXPECT_EQ(result.liquid.pressure, pressure);
        EXPECT_FALSE(result.liquid.source);
        EXPECT_EQ(result.background, background);
    }
};

void with_cave_liquid(GameTest& fixture, Vec2U const& size, auto&& test) {
    auto& root = fixture.root();
    auto materials = root.content().get<MaterialDatabase>();
    ASSERT_TRUE(materials) << materials.error().what();
    auto wall = (*materials)->material_id("cobblestone");
    auto dirt = (*materials)->material_id("dirt");
    ASSERT_TRUE(wall && dirt);
    auto liquids = root.content().get<LiquidsDatabase>();
    ASSERT_TRUE(liquids) << liquids.error().what();
    auto water = (*liquids)->liquid_id("water");
    ASSERT_TRUE(water) << water.error().what();

    auto worldFile = File::ephemeral_file(root.random());
    ASSERT_TRUE(worldFile) << worldFile.error().what();
    auto world = WorldServer::create(root, size, std::move(*worldFile));
    ASSERT_TRUE(world) << world.error().what();
    auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
    auto storageFile = File::ephemeral_file(root.random());
    ASSERT_TRUE(storageFile) << storageFile.error().what();
    auto generator = std::make_shared<WorldGenerator>(**world);
    auto storage =
        WorldStorage::create(WorldServices(root), size, std::move(*storageFile), generator);
    ASSERT_TRUE(storage) << storage.error().what();
    auto closeStorage = make_scope_exit([&] { EXPECT_TRUE((*storage)->close()); });

    // Supply exact tiles at the stage boundary and run the real CaveLiquid stage,
    // without Finalize or a liquid update altering the generated pressures.
    CaveLiquidFixture cave{**world, **storage, *generator, *wall, *dirt, *water};
    auto const& tiles = (*storage)->tile_array();
    for (unsigned y = 0; y < size.y(); y += WORLD_SECTOR_SIZE) {
        for (unsigned x = 0; x < size.x(); x += WORLD_SECTOR_SIZE) {
            auto sector = tiles->sector_for(Vec2I{static_cast<int>(x), static_cast<int>(y)});
            auto loaded = (*storage)->load_sector(sector);
            ASSERT_TRUE(loaded) << loaded.error().what();
            auto const region = tiles->sector_region(sector);
            for (int row = region.y_min(); row < region.y_max(); ++row) {
                for (int column = region.x_min(); column < region.x_max(); ++column) {
                    auto& tile = cave.tile({column, row});
                    tile.foreground = *wall;
                    tile.background = EMPTY_MATERIAL_ID;
                    tile.dungeonId = NO_DUNGEON_ID;
                    tile.blockBiomeIndex = 1;
                }
            }
        }
    }
    test(cave);
}

const GameTestRegistration CAVE_LIQUID_STEPS(
    "CaveLiquidGeneration", "SolidSeedFillsStaircaseToItsLowestOpening", [](GameTest& fixture) {
        with_cave_liquid(fixture, {96, 96}, [](CaveLiquidFixture& cave) {
            ASSERT_TRUE(cave.set_layout(4.0f));  // Only seed in this sector: (50, 50).
            cave.clear_foreground({{47, 48},
                                   {48, 48},
                                   {49, 48},
                                   {47, 49},
                                   {48, 49},
                                   {49, 49},
                                   {47, 50},
                                   {49, 50},
                                   {49, 51}});
            cave.tile({48, 48}).background = cave.wall;
            auto generated = cave.generate({1, 1});
            ASSERT_TRUE(generated) << generated.error().what();
            for (int y = 48; y <= 51; ++y) {
                for (int x = 46; x <= 50; ++x) {
                    float const pressure = x >= 47 && x <= 49 && y <= 49 ? 50.0f - y : 0.0f;
                    auto const background = x == 48 && y == 48 ? cave.wall
                                            : pressure > 0     ? cave.biomeBlock
                                                               : EMPTY_MATERIAL_ID;
                    cave.expect_tile({x, y}, pressure, background);
                }
            }
        });
    });

const GameTestRegistration
    CAVE_LIQUID_LEAK("CaveLiquidGeneration", "RejectedEmptyTileLeaksSidewaysAndUpButNotDown",
                     [](GameTest& fixture) {
                         with_cave_liquid(fixture, {96, 96}, [](CaveLiquidFixture& cave) {
                             ASSERT_TRUE(cave.set_layout(4.0f));
                             cave.clear_foreground({{49, 48},
                                                    {51, 48},
                                                    {49, 49},
                                                    {50, 49},
                                                    {51, 49},
                                                    {49, 50},
                                                    {51, 50},
                                                    {49, 51},
                                                    {48, 51}});
                             // The protected empty tile is not a candidate, but leaks into both
                             // sides and up through the open passage above the left branch.
                             cave.tile({50, 49}).dungeonId = 42;
                             auto generated = cave.generate({1, 1});
                             ASSERT_TRUE(generated) << generated.error().what();
                             for (int y = 48; y <= 51; ++y) {
                                 for (int x = 48; x <= 52; ++x) {
                                     bool const bottom = y == 48 && (x == 49 || x == 51);
                                     cave.expect_tile({x, y}, bottom ? 1.0f : 0.0f,
                                                      bottom ? cave.biomeBlock : EMPTY_MATERIAL_ID);
                                 }
                             }
                         });
                     });

const GameTestRegistration CAVE_LIQUID_SEAM(
    "CaveLiquidGeneration", "WrappedClustersKeepTheirAsymmetricSeamPressure",
    [](GameTest& fixture) {
        with_cave_liquid(fixture, {17, 96}, [](CaveLiquidFixture& cave) {
            ASSERT_TRUE(cave.set_layout(4.0f));  // Only seed in this sector: (0, 50).
            cave.clear_foreground({{16, 48},
                                   {0, 48},
                                   {1, 48},
                                   {16, 49},
                                   {0, 49},
                                   {1, 49},
                                   {16, 50},
                                   {1, 50},
                                   {16, 51},
                                   {1, 51}});
            auto generated = cave.generate({0, 1});
            ASSERT_TRUE(generated) << generated.error().what();
            // The -1 search column writes physical column 16. Its middle cell
            // is not clustered through -1 neighbors, unlike the canonical column 1.
            for (int y = 47; y <= 52; ++y) {
                for (int x = 0; x < 17; ++x) {
                    float pressure = 0.0f;
                    if ((x == 16 || x == 0 || x == 1) && y >= 48 && y <= 50 && !(x == 0 && y == 50))
                        pressure = x == 16 && y == 49 ? 1.0f : 51.0f - y;
                    cave.expect_tile({x, y}, pressure,
                                     pressure > 0 ? cave.biomeBlock : EMPTY_MATERIAL_ID);
                }
            }
        });
    });

const GameTestRegistration CAVE_LIQUID_BOUNDARIES(
    "CaveLiquidGeneration", "PartialTopSectorEndsBeforeNextSeedAndBottomEdgeLeaks",
    [](GameTest& fixture) {
        with_cave_liquid(fixture, {17, 50}, [](CaveLiquidFixture& cave) {
            cave.clear_foreground({{7, 47}, {7, 48}, {7, 49}, {10, 0}, {10, 1}, {10, 2}});
            auto& center = cave.tile({8, 41});
            center.blockBiomeIndex = NULL_BIOME_INDEX;
            ASSERT_TRUE(cave.set_layout(4.0f));  // The next world-grid row (50) is exclusive.
            ASSERT_TRUE(cave.generate({0, 1}));
            cave.expect_tile({7, 47}, 0, EMPTY_MATERIAL_ID);

            center.blockBiomeIndex = 1;
            ASSERT_TRUE(cave.set_layout(100.0f));
            auto generatedTop = cave.generate({0, 1});
            ASSERT_TRUE(generatedTop) << generatedTop.error().what();
            cave.expect_tile({7, 47}, 2, cave.biomeBlock);
            cave.expect_tile({7, 48}, 1, cave.biomeBlock);
            cave.expect_tile({7, 49}, 0, EMPTY_MATERIAL_ID);

            auto generatedBottom = cave.generate({0, 0});
            ASSERT_TRUE(generatedBottom) << generatedBottom.error().what();
            for (int y = 0; y <= 2; ++y)
                cave.expect_tile({10, y}, 0, EMPTY_MATERIAL_ID);
        });
    });

const GameTestRegistration CAVE_LIQUID_ERRORS(
    "CaveLiquidGeneration", "RejectsBadDensityAndPreservesBiomeLookupBoundary",
    [](GameTest& fixture) {
        with_cave_liquid(fixture, {96, 96}, [](CaveLiquidFixture& cave) {
            auto& center = cave.tile({48, 48});
            center.blockBiomeIndex = NULL_BIOME_INDEX;
            for (float density : {0.0f, -0.0f, 5.0e-8f}) {
                ASSERT_TRUE(cave.set_layout(density, false));
                auto generated = cave.generate({1, 1});
                ASSERT_TRUE(generated) << generated.error().what();
            }

            for (float density :
                 {-1.0f, 101.0f, std::numeric_limits<float>::quiet_NaN(),
                  std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                  4.0e-8f, std::numeric_limits<float>::min()}) {
                ASSERT_TRUE(cave.set_layout(density, false));
                auto rejected = cave.generate({1, 1});
                ASSERT_FALSE(rejected) << "seed density: " << density;
                EXPECT_NE(std::string_view{rejected.error().what()}.find("Cave liquid seed"),
                          std::string_view::npos);
            }

            // A seed still requires a center biome even with no candidates and
            // with background enclosure disabled.
            ASSERT_TRUE(cave.set_layout(4.0f, false));
            auto missing = cave.generate({1, 1});
            ASSERT_FALSE(missing);
            EXPECT_NE(std::string_view{missing.error().what()}.find("sector center"),
                      std::string_view::npos);
            center.blockBiomeIndex = 250;
            auto badBiome = cave.world.world_template()->biome(center.blockBiomeIndex);
            auto rejected = cave.generate({1, 1});
            ASSERT_FALSE(badBiome);
            ASSERT_FALSE(rejected);
            EXPECT_EQ(rejected.error().what(), badBiome.error().what());
        });
    });

const GameTestRegistration
    CAVE_LIQUID_LARGE_POOL("CaveLiquidGeneration", "OneSideOpeningDrainsTheWholeBasinUntilResealed",
                           [](GameTest& fixture) {
                               with_cave_liquid(fixture, {96, 96}, [](CaveLiquidFixture& cave) {
                                   ASSERT_TRUE(cave.set_layout(100.0f));
                                   for (int x = 3; x <= 93; ++x)
                                       for (int y = 3; y <= 63; ++y)
                                           cave.tile({x, y}).foreground = EMPTY_MATERIAL_ID;

                                   // x=1 is the outer search boundary. A single opening at the
                                   // bottom reaches every candidate, including diagonal sectors.
                                   cave.clear_foreground({{2, 3}});
                                   ASSERT_TRUE(cave.generate({1, 1}));
                                   for (int x = 3; x <= 93; ++x)
                                       for (int y = 3; y <= 63; ++y)
                                           cave.expect_tile({x, y}, 0, EMPTY_MATERIAL_ID);

                                   cave.tile({2, 3}).foreground = cave.wall;
                                   ASSERT_TRUE(cave.generate({1, 1}));
                                   for (int x = 3; x <= 93; ++x)
                                       for (int y = 3; y <= 63; ++y)
                                           cave.expect_tile({x, y}, 64.0f - y, cave.biomeBlock);
                               });
                           });

const GameTestRegistration
    CAVE_LIQUID_FOREIGN("CaveLiquidGeneration",
                        "LayoutChangesRefreshBordersWithoutOverwritingForeignLiquid",
                        [](GameTest& fixture) {
                            with_cave_liquid(fixture, {96, 96}, [](CaveLiquidFixture& cave) {
                                auto liquids = cave.world.root().content().get<LiquidsDatabase>();
                                ASSERT_TRUE(liquids);
                                auto lava = (*liquids)->liquid_id("lava");
                                ASSERT_TRUE(lava);
                                cave.clear_foreground({{30, 49},
                                                       {31, 49},
                                                       {32, 49},
                                                       {33, 49},
                                                       {34, 49},
                                                       {31, 48},
                                                       {31, 47},
                                                       {34, 48},
                                                       {34, 47}});
                                auto& foreign = cave.tile({32, 49});
                                foreign.liquid = LiquidStore::endless(*lava, 7.0f);
                                cave.tile({31, 47}).background = cave.wall;
                                cave.tile({31, 48}).background = cave.wall;
                                ASSERT_TRUE(cave.set_layout(100.0f, false));
                                ASSERT_TRUE(cave.generate({1, 1}));
                                // The solid seeds in column 32 also propose cells to their left.
                                // Only the branch with a background accepts water in this layout.
                                cave.expect_tile({31, 47}, 2, cave.wall);
                                cave.expect_tile({31, 48}, 1, cave.wall);
                                cave.expect_tile({34, 47}, 0, EMPTY_MATERIAL_ID);

                                ASSERT_TRUE(cave.set_layout(100.0f, true));
                                ASSERT_TRUE(cave.generate({1, 1}));
                                for (int x : {30, 31, 33, 34})
                                    cave.expect_tile({x, 49}, 0, EMPTY_MATERIAL_ID);
                                for (int y : {47, 48}) {
                                    cave.expect_tile({31, y}, 49.0f - y, cave.wall);
                                    cave.expect_tile({34, y}, 49.0f - y, cave.biomeBlock);
                                }
                                EXPECT_EQ(foreign.liquid.liquid, *lava);
                                EXPECT_TRUE(foreign.liquid.source);
                                EXPECT_EQ(foreign.liquid.pressure, 7.0f);
                            });
                        });

const GameTestRegistration CAVE_LIQUID_OWNER_WINDOW(
    "WorldStorageGeneration", "DryBordersSettleOnlyReachableBuildingOwners", [](GameTest& fixture) {
        with_cave_liquid(fixture, {224, 224}, [](CaveLiquidFixture& cave) {
            using Level = SectorGenerationLevel;
            ASSERT_TRUE(cave.set_layout(0.0f));
            cave.clear_foreground({{96, 110}, {127, 110}});
            auto active = cave.storage.activate_sector({3, 3});
            ASSERT_TRUE(active) << active.error().what();
            for (unsigned y = 0; y < 7; ++y)
                for (unsigned x = 0; x < 7; ++x) {
                    auto level = cave.storage.sector_generation_level({x, y});
                    ASSERT_TRUE(level);
                    if (x == 3 && y == 3)
                        EXPECT_EQ(*level, Level::Complete);
                    else if (x >= 2 && x <= 4 && y >= 2 && y <= 4)
                        EXPECT_EQ(*level, Level::MicroDungeons);
                    else
                        EXPECT_EQ(*level, Level::None);
                }
            cave.expect_tile({96, 110}, 0, EMPTY_MATERIAL_ID);
        });
    });

const GameTestRegistration CAVE_LIQUID_INCOMING(
    "WorldStorageGeneration", "OnlyReachableSeedsFillBeforeActivationInEitherOrder",
    [](GameTest& fixture) {
        for (bool sourceFirst : {false, true}) {
            with_cave_liquid(fixture, {224, 224}, [&](CaveLiquidFixture& cave) {
                using Level = SectorGenerationLevel;
                WorldStorage::Sector const target{3, 3}, source{3, 4};
                ASSERT_TRUE(cave.set_layout(2.0f));  // Grid points at (100, 100) and (100, 150).
                for (int y = 126; y < 150; ++y)
                    cave.tile({100, y}).foreground = EMPTY_MATERIAL_ID;
                if (sourceFirst)
                    ASSERT_TRUE(cave.storage.activate_sector(source));
                auto active = cave.storage.activate_sector(target);
                ASSERT_TRUE(active) << active.error().what();
                EXPECT_EQ(cave.storage.sector_generation_level(source),
                          sourceFirst ? Level::Complete : Level::CaveLiquid);
                EXPECT_EQ(cave.storage.sector_generation_level({3, 2}), Level::MicroDungeons);
                EXPECT_EQ(cave.storage.sector_generation_level({3, 1}), Level::None);
                cave.expect_tile({100, 126}, 24, cave.biomeBlock);
                cave.expect_tile({100, 127}, 23, cave.biomeBlock);
                cave.expect_tile({100, 128}, 22, cave.biomeBlock);
                ASSERT_TRUE(cave.storage.activate_sector(source));
                cave.expect_tile({100, 126}, 24, cave.biomeBlock);
            });
        }
    });

const GameTestRegistration
    CAVE_LIQUID_SEALED("WorldStorageGeneration", "LaterSourceCannotFloodAnExcavatedSealedWall",
                       [](GameTest& fixture) {
                           with_cave_liquid(fixture, {224, 224}, [](CaveLiquidFixture& cave) {
                               ASSERT_TRUE(cave.set_layout(2.0f));
                               ASSERT_TRUE(cave.storage.activate_sector({3, 3}));
                               EXPECT_EQ(cave.storage.sector_generation_level({3, 4}),
                                         SectorGenerationLevel::MicroDungeons);
                               for (int y = 126; y < 150; ++y)
                                   cave.tile({100, y}).foreground = EMPTY_MATERIAL_ID;
                               ASSERT_TRUE(cave.storage.activate_sector({3, 4}));
                               cave.expect_tile({100, 127}, 0, EMPTY_MATERIAL_ID);
                           });
                       });

const GameTestRegistration ASYNC_TERRAIN(
    "WorldStorageGeneration", "PendingBaseYieldsThenRepairsOnlyPaintedCells",
    [](GameTest& fixture) {
        with_cave_liquid(fixture, {157, 27}, [&](CaveLiquidFixture& cave) {
            ASSERT_TRUE(cave.set_layout(0.f));
            auto& storage = cave.storage;
            WorldStorage::Sector const key{4, 0};
            auto& cells = storage.tile_array()->sector_array(key)->get();
            for (int x = 0; x < 29; ++x)
                for (int y = 0; y < 27; ++y)
                    cells(x, y) = ServerTile{};
            cells(29, 0).blockBiomeIndex = 250;
            cells(0, 27).blockBiomeIndex = 251;

            WorldServices services(fixture.root());
            auto cpu = services.execution.scheduler();
            auto workers = services.execution.workers();
            ASSERT_TRUE(cpu && workers);
            auto& stats = generation::gProfile.emplace();
            auto reset = make_scope_exit([] { generation::gProfile.reset(); });
            WorldStorage::GenerationSlice slice{{},
                                                std::chrono::steady_clock::time_point::max(),
                                                true,
                                                true};
            {
                // No compute lane can finish a plan in this owner turn.
                std::counting_semaphore<> entered{0}, release{0};
                ExecutionScope busy(*cpu);
                auto count = workers->get().worker_count();
                auto unblock = make_scope_exit([&] { release.release(count); });
                for (std::size_t i = 0; i < count; ++i)
                    busy.submit([&](std::stop_token) -> ExecutionResult {
                        entered.release();
                        release.acquire();
                        return ExecutionStatus::Succeeded;
                    });
                for (std::size_t i = 0; i < count; ++i)
                    ASSERT_TRUE(entered.try_acquire_for(std::chrono::seconds(5)));
                ASSERT_TRUE(storage.queue_sector_activation(key));
                ASSERT_TRUE(storage.generate_queue(1, {}, {}, true, slice));
                EXPECT_EQ(stats.asyncYielded, 1u);
                EXPECT_EQ(storage.sector_generation_level(key), SectorGenerationLevel::None);
                EXPECT_EQ(cells(28, 26).foreground, NULL_MATERIAL_ID);
                // A different viewer wins the next turn while all lanes are
                // occupied. Mandatory demand must not cancel the first view.
                std::array const other{WorldStorage::Sector{2, 0}};
                auto publication = fixture.root().assets_generation();
                ASSERT_TRUE(cave.generator.plan_sectors(storage, other, publication));
                EXPECT_EQ(cave.generator.consume_plan(storage, other.front(), publication, false),
                          WorldGeneratorFacade::BasePlan::Miss);
                EXPECT_EQ(cave.generator.consume_plan(storage, key, publication, true),
                          WorldGeneratorFacade::BasePlan::Pending);
                EXPECT_EQ(stats.asyncFallback, 1u);
                auto& pool = cells(11, 8);
                pool.foreground = pool.background = EMPTY_MATERIAL_ID;
                pool.liquid = LiquidStore::endless(cave.water, 9.f);
                pool.dungeonId = 47;
                cells(28, 26).foreground = STRUCTURE_MATERIAL_ID;
                cells(28, 26).foregroundHueShift = 37;
                // Release one lane through a FIFO fence. Releasing them all
                // would let a neighboring plan win try-lock admission instead.
                std::binary_semaphore passed{0};
                ExecutionScope fence(*cpu);
                fence.submit([&](std::stop_token) -> ExecutionResult {
                    passed.release();
                    return ExecutionStatus::Succeeded;
                });
                release.release();
                ASSERT_TRUE(passed.try_acquire_for(std::chrono::seconds(5)));
            }
            ASSERT_TRUE(storage.generate_queue(1, {}, {}, true, slice));
            ASSERT_EQ(storage.sector_generation_level(key), SectorGenerationLevel::BaseTiles);
            // The worker missed the second viewer's base deadline. Its
            // candidate list is still useful after synchronous base demand.
            WorldStorage::Sector const other{2, 0};
            ASSERT_TRUE(cave.generator.generate_sector_level(storage, other,
                                                             SectorGenerationLevel::BaseTiles));
            ASSERT_TRUE(cave.generator.generate_sector_level(storage, other,
                                                             SectorGenerationLevel::MicroDungeons));
            EXPECT_EQ(stats.asyncReused, 1u);
            EXPECT_EQ(stats.microHits, 1u);
            EXPECT_EQ(stats.asyncCommitted, 1u);
            EXPECT_EQ(stats.asyncRepaired, 2u);
            EXPECT_EQ(cells(28, 26).foreground, STRUCTURE_MATERIAL_ID);
            EXPECT_EQ(cells(28, 26).foregroundHueShift, 37);
            EXPECT_NE(cells(28, 26).background, NULL_MATERIAL_ID);
            EXPECT_TRUE(cells(11, 8).liquid.source);
            EXPECT_EQ(cells(11, 8).liquid.pressure, 9.f);
            EXPECT_EQ(cells(11, 8).dungeonId, 47);
            EXPECT_EQ(cells(29, 0).blockBiomeIndex, 250);
            EXPECT_EQ(cells(0, 27).blockBiomeIndex, 251);
            EXPECT_EQ(cells(2, 9).blockBiomeIndex, 1);
        });
    });

const GameTestRegistration ASYNC_REVISION(
    "WorldStorageGeneration", "RetiresReplacedTerrainAndDrainsReservationsOnUnload",
    [](GameTest& fixture) {
        with_cave_liquid(fixture, {96, 96}, [&](CaveLiquidFixture& cave) {
            ASSERT_TRUE(cave.set_layout(0.f));
            auto& storage = cave.storage;
            auto& generator = cave.generator;
            auto publication = fixture.root().assets_generation();
            std::array const targets{WorldStorage::Sector{1, 1}, WorldStorage::Sector{2, 2}};
            auto& marker = cave.tile({37, 43});
            marker.blockBiomeIndex = 250;
            WorldServices services(fixture.root());
            auto& pressure = services.execution.world_budget();
            auto baseline = pressure.resident_bytes();
            auto& stats = generation::gProfile.emplace();
            auto reset = make_scope_exit([] { generation::gProfile.reset(); });
            ASSERT_TRUE(generator.plan_sectors(storage, targets, publication));
            ASSERT_TRUE(cave.set_layout(1.f));
            EXPECT_EQ(generator.consume_plan(storage, targets[0], publication, true),
                      WorldGeneratorFacade::BasePlan::Miss);
            EXPECT_EQ(generator.consume_plan(storage, targets[1], publication + 1, true),
                      WorldGeneratorFacade::BasePlan::Miss);
            EXPECT_EQ(marker.blockBiomeIndex, 250);
            generator.stop_planning();
            EXPECT_EQ(stats.asyncStale, 2u);
            EXPECT_EQ(stats.asyncCancelled, stats.asyncStale);
            EXPECT_EQ(stats.asyncCpuNs, stats.asyncLostCpuNs);
            EXPECT_EQ(pressure.resident_bytes(), baseline);
            ASSERT_TRUE(generator.plan_sectors(storage, targets, publication));
            EXPECT_EQ(generator.consume_plan(storage, targets[1], publication + 1, true),
                      WorldGeneratorFacade::BasePlan::Miss);
            ASSERT_TRUE(storage.unload_all(true));
            ASSERT_TRUE(storage.load_sector(targets[0]));
            EXPECT_EQ(cave.tile({37, 43}).blockBiomeIndex, 250);
            ASSERT_TRUE(storage.activate_sector(targets[0]));
            EXPECT_TRUE(storage.sector_active(targets[0]));
        });
    });

const GameTestRegistration ASYNC_FORECAST(
    "WorldStorageGeneration", "OverlappingViewsShareWorkAndMissesShortenLead",
    [](GameTest& fixture) {
        with_cave_liquid(fixture, {320, 96}, [&](CaveLiquidFixture& cave) {
            ASSERT_TRUE(cave.set_layout(0.f));
            using View = WorldStorage::GenerationView;
            using Time = std::chrono::steady_clock::time_point;
            auto& storage = cave.storage;
            auto& stats = generation::gProfile.emplace();
            auto reset = make_scope_exit([] { generation::gProfile.reset(); });
            std::array views{View(RectF(64, 32, 96, 64), {80, 48}, {160, 0}),
                             View(RectF(96, 32, 128, 64), {112, 48}, {-160, 0})};
            auto initial = cave.generator.plan_capacity();
            ASSERT_TRUE(storage.queue_sector_activation({2, 1}));
            ASSERT_TRUE(storage.queue_sector_activation({3, 1}));
            WorldStorage::GenerationSlice slice{views, Time::min(), true, true};
            // An expired spare turn plans without publishing any terrain.
            ASSERT_TRUE(storage.generate_queue(1, {}, {}, true, slice));
            EXPECT_GT(stats.asyncShared, 0u);
            EXPECT_EQ(storage.sector_generation_level({2, 1}), SectorGenerationLevel::None);
            EXPECT_EQ(storage.sector_generation_level({3, 1}), SectorGenerationLevel::None);
            auto first = stats.asyncSubmitted;
            ASSERT_TRUE(storage.generate_queue(1, {}, {}, true, slice));
            EXPECT_EQ(stats.asyncSubmitted, first);
            // Repeatedly withdraw the windows, without rebuilding the world.
            auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (cave.generator.plan_capacity() == initial &&
                   std::chrono::steady_clock::now() < until) {
                ASSERT_TRUE(storage.generate_queue(0, {}, {}, true, slice));
                ASSERT_TRUE(storage.generate_queue(1, {}, {}, true, slice));
                std::this_thread::yield();
            }
            ASSERT_LT(cave.generator.plan_capacity(), initial);
            auto lead = views.front().lead[0];
            storage.tune_prediction(views);
            EXPECT_GT(views.front().lead[0], 0.f);
            EXPECT_LT(views.front().lead[0], lead);
            EXPECT_EQ(views.back().lead[0], -views.front().lead[0]);
            storage.stop_planning();
            EXPECT_EQ(stats.asyncCancelled, stats.asyncSubmitted);
            EXPECT_EQ(stats.asyncCancelled, stats.asyncEvicted + stats.asyncAbandoned);
            EXPECT_EQ(stats.asyncCpuNs, stats.asyncLostCpuNs);
        });
    });

const GameTestRegistration GENERATION_INTEREST(
    "WorldStorageGeneration", "VisibleBeforeLeadAndReversalRetiresOnlyOldInterest",
    [](GameTest& fixture) {
        using Sector = WorldStorage::Sector;
        using Interest = WorldStorage::Interest;
        using View = WorldStorage::GenerationView;
        using Slice = WorldStorage::GenerationSlice;
        using Time = std::chrono::steady_clock::time_point;
        using Level = SectorGenerationLevel;
        Vec2U const size{512, 160};
        auto& root = fixture.root();
        WorldServices services(root);
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto world = WorldServer::create(root, size, std::move(*file));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto device = File::ephemeral_file(root.random());
        ASSERT_TRUE(device);
        auto made = WorldStorage::create(services, size, std::move(*device),
                                         std::make_shared<WorldGenerator>(**world));
        ASSERT_TRUE(made) << made.error().what();
        auto& storage = **made;
        auto closeStorage = make_scope_exit([&] { EXPECT_TRUE(storage.close()); });
        auto level = [&](Sector sector) {
            return storage.sector_generation_level(sector).value_or(Level::None);
        };

        Sector const seam{15, 2}, forward{1, 2}, reverse{13, 2}, stale{8, 2}, script{5, 2};
        RectF window(-16.f, 72.f, 16.f, 88.f);
        std::array views{View(window, {2, 80}, {1200, 0})};
        EXPECT_EQ(views.front().lead, Vec2F(4.f * WORLD_SECTOR_SIZE, 0));
        auto run = [&](Time deadline, bool idle, std::size_t cap = 6) {
            return storage.generate_queue(cap, {}, {}, true, Slice{views, deadline, idle});
        };
        ASSERT_TRUE(storage.queue_sector_activation(seam, Interest::Monitored));
        ASSERT_TRUE(storage.queue_sector_activation(forward, Interest::Forecast));
        ASSERT_TRUE(storage.queue_sector_activation(reverse, Interest::Monitored));
        ASSERT_TRUE(storage.queue_sector_activation(stale, Interest::Monitored));
        storage.finish_interest(Time::min());
        ASSERT_TRUE(run(Time::min(), true));
        EXPECT_EQ(level(seam), Level::None);
        // A demand-only turn must ignore forecasts but serve wrapped views.
        auto catchUp = [&] {
            return storage.generate_queue(1, {}, {}, true, Slice{views, Time::max(), true, true, true});
        };
        ASSERT_TRUE(run(Time::min(), false));
        EXPECT_EQ(level(seam), Level::BaseTiles);
        EXPECT_EQ(level(forward), Level::None);
        EXPECT_EQ(level(reverse), Level::None);

        // Drop the old view and keep only its flanks. Neither a stale request
        // nor the expired partial sector may be completed by the next drain.
        ASSERT_TRUE(storage.queue_sector_activation(forward, Interest::Forecast));
        ASSERT_TRUE(storage.queue_sector_activation(reverse, Interest::Monitored));
        storage.finish_interest(Time::min());
        ASSERT_TRUE(catchUp());
        EXPECT_EQ(level(forward), Level::None);
        ASSERT_TRUE(run(Time::max(), false, 1));
        EXPECT_EQ(level(forward), Level::BaseTiles);
        EXPECT_EQ(level(reverse), Level::None);
        views.front() = View(window, {2, 80}, {-120, 0});
        ASSERT_TRUE(run(Time::max(), true, 1));
        EXPECT_EQ(level(reverse), Level::BaseTiles);
        auto ttl = storage.sector_time_to_live(forward);
        ASSERT_TRUE(ttl);
        ASSERT_TRUE(storage.queue_sector_activation(forward, Interest::Forecast));
        EXPECT_EQ(storage.sector_time_to_live(forward), ttl);
        ASSERT_TRUE(storage.queue_sector_activation(script, Interest::Forecast));
        ASSERT_TRUE(storage.queue_sector_activation(script));
        ASSERT_TRUE(storage.queue_sector_activation(script, Interest::Monitored));
        storage.finish_interest(Time::min());
        storage.finish_interest(Time::min());
        ASSERT_TRUE(storage.queue_sector_activation(stale, Interest::Arrival));
        EXPECT_TRUE(storage.pending_arrival(Time::min()));
        storage.finish_interest(Time::max());
        EXPECT_FALSE(storage.pending_arrival(Time::max()));
        ASSERT_TRUE(storage.generate_queue({}));
        EXPECT_TRUE(storage.sector_active(script));
        EXPECT_EQ(level(seam), Level::BaseTiles);
        EXPECT_EQ(level(forward), Level::BaseTiles);
        EXPECT_EQ(level(reverse), Level::BaseTiles);
        EXPECT_EQ(level(stale), Level::None);
        ASSERT_TRUE(storage.queue_sector_activation(stale, Interest::Arrival));
        ASSERT_TRUE(storage.queue_sector_activation(stale, Interest::Monitored));
        storage.finish_interest(Time::max());
        ASSERT_TRUE(run(Time::max(), true));
        EXPECT_EQ(level(stale), Level::None);
        ASSERT_TRUE(run(Time::max(), false, 1));
        EXPECT_EQ(level(stale), Level::BaseTiles);
        // A distant explicit callback survives cancellation, but must not
        // overtake the player's sector on every refresh.
        ASSERT_TRUE(storage.queue_sector_activation(seam, Interest::Monitored));
        ASSERT_TRUE(storage.queue_sector_activation(stale));
        storage.finish_interest(Time::min());
        ASSERT_TRUE(catchUp());
        EXPECT_EQ(level(seam), Level::MicroDungeons);
        EXPECT_EQ(level(stale), Level::BaseTiles);

        auto& pressure = services.execution.world_budget();
        {
            WorldPressure::Reservation busy(pressure, 512u << 20);
            EXPECT_FALSE(storage.spare_capacity());
        }
        EXPECT_TRUE(storage.spare_capacity());
        ASSERT_TRUE(storage.tick(*ttl + 1000.f));
        EXPECT_EQ(storage.sector_load_level(forward), SectorLoadLevel::None);
        ASSERT_TRUE(storage.activate_sector(forward));
        EXPECT_TRUE(storage.sector_active(forward));
    });

const GameTestRegistration FINITE_GENERATION_ORDER(
    "WorldStorageGeneration", "FiniteBudgetPreservesPriorityTiesAndDependencies",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        Vec2U const size{500, 160};
        auto worldFile = File::ephemeral_file(root.random());
        ASSERT_TRUE(worldFile) << worldFile.error().what();
        auto world = WorldServer::create(root, size, std::move(*worldFile));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });

        auto storageFile = File::ephemeral_file(root.random());
        ASSERT_TRUE(storageFile) << storageFile.error().what();
        auto storage = WorldStorage::create(WorldServices(root), size, std::move(*storageFile),
                                            std::make_shared<WorldGenerator>(**world));
        ASSERT_TRUE(storage) << storage.error().what();
        auto closeStorage = make_scope_exit([&] { EXPECT_TRUE((*storage)->close()); });

        using Level = SectorGenerationLevel;
        using Positions = WorldStorage::GenerationPriorityPositions;
        WorldStorage::Sector const left{0, 2}, right{9, 2}, far{3, 2}, seam{15, 2};
        std::array const sectors{left, far, right, seam};
        auto level = [&](WorldStorage::Sector sector) {
            return (*storage)->sector_generation_level(sector).value_or(Level::None);
        };
        // With just one valid entry, priority collection must remain unnecessary.
        // Check this before spending a budget so a regression fails rather than spins.
        WorldStorage::Sector const invalid{16, 2};
        ASSERT_TRUE((*storage)->queue_sector_activation(left));
        ASSERT_TRUE((*storage)->queue_sector_activation(invalid));
        bool collected = false;
        ASSERT_TRUE((*storage)->generate_queue(0, [&] {
            collected = true;
            return Positions{};
        }));
        ASSERT_FALSE(collected);
        for (auto const& sector : sectors)
            ASSERT_TRUE((*storage)->queue_sector_activation(sector));

        // The right sector was queued more recently. Its squared distance is
        // slightly higher than the left's, but both vmag distances round to 16.
        // The clipped seam sector would come first if the distance wrapped.
        ASSERT_TRUE((*storage)->generate_queue(0, [] {
            return Positions{{0.0f, 80.0f}, {320.0f, 80.005f}};
        }));
        for (auto const& sector : sectors)
            EXPECT_EQ(level(sector), Level::None);

        // The zero-budget sort persists even when the next call supplies no positions.
        // A speculative read across the seam must not consume generation
        // budget or make the predicted sector resident before its turn.
        bool predicted = false;
        ASSERT_TRUE((*storage)->generate_queue(1, {}, [&] {
            predicted = true;
            return Positions{{-4.0f, 80.0f}};
        }));
        EXPECT_TRUE(predicted);
        EXPECT_EQ((*storage)->sector_load_level(seam), SectorLoadLevel::None);
        EXPECT_EQ(level(right), Level::BaseTiles);
        for (auto const& sector : {left, far, seam})
            EXPECT_EQ(level(sector), Level::None);

        // Without a placement the head needs no neighboring base pass.
        ASSERT_TRUE((*storage)->generate_queue(1));
        EXPECT_EQ(level({8, 1}), Level::None);
        EXPECT_EQ(level(right), Level::MicroDungeons);
        for (auto const& sector : {left, far, seam})
            EXPECT_EQ(level(sector), Level::None);

        ASSERT_TRUE((*storage)->generate_queue(1, [] {
            return Positions{{16.0f, 80.0f}, {200.0f, 80.0f}};
        }));
        EXPECT_EQ(level(left), Level::BaseTiles);
        EXPECT_EQ(level(right), Level::MicroDungeons);
        EXPECT_EQ(level(far), Level::None);
        EXPECT_EQ(level(seam), Level::None);

        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/worldstorage.config");
        ASSERT_TRUE(config) << config.error().what();
        auto lifetime = config->get<float>("generationQueueTimeToLive");
        ASSERT_TRUE(lifetime) << lifetime.error().what();
        ASSERT_TRUE((*storage)->tick(*lifetime * 0.75f));
        // Moving the old entry to the head does not renew its queue lifetime.
        ASSERT_TRUE((*storage)->queue_sector_activation(far));
        ASSERT_TRUE((*storage)->tick(*lifetime * 0.5f));
        ASSERT_TRUE((*storage)->queue_sector_activation(seam));
        ASSERT_TRUE((*storage)->generate_queue(1, [] {
            return Positions{{112.0f, 80.0f}};  // The expired sector would win.
        }));
        EXPECT_EQ(level(far), Level::None);
        EXPECT_EQ(level(seam), Level::BaseTiles);
        ASSERT_TRUE((*storage)->queue_sector_activation(invalid));
        ASSERT_TRUE((*storage)->generate_queue(std::nullopt));
        EXPECT_EQ(level(seam), Level::Complete);
        EXPECT_FALSE((*storage)->sector_generation_level(invalid));
    });

const GameTestRegistration TILE_SECTOR_VERSIONS(
    "WorldStoragePersistence", "ConsecutiveTileFormatsAndTruncatedSectors", [](GameTest& fixture) {
        using namespace std::string_view_literals;
        // Disk uses foreground first and stores all material fields even for empty layers.
        constexpr auto PREFIX = "\xff\xff\x11\x02\xff\xff\x12"
                                "\xff\xfe\x21\x03\xff\xff\x22"
                                "\0\0\0\0\0\0\0\0\0\0\x02"sv;
        auto& root = fixture.root();
        constexpr Vec2U SIZE{WORLD_SECTOR_SIZE, WORLD_SECTOR_SIZE};
        WorldStorage::Sector const sector{0, 0};
        auto device = File::ephemeral_file(root.random());
        ASSERT_TRUE(device) << device.error().what();
        auto world = WorldServer::create(root, SIZE, std::move(*device));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto generator = std::make_shared<WorldGenerator>(**world);
        auto seedDevice = File::ephemeral_file(root.random());
        ASSERT_TRUE(seedDevice) << seedDevice.error().what();
        auto seed =
            WorldStorage::create(WorldServices(root), SIZE, std::move(*seedDevice), generator);
        ASSERT_TRUE(seed) << seed.error().what();
        auto chunks = (*seed)->read_chunks();
        ASSERT_TRUE(chunks) << chunks.error().what();
        ASSERT_TRUE((*seed)->close());
        auto key = ByteArray::from_string("\x01\0\0\0\0"sv);

        for (auto version : {416u, 417u, 418u}) {
            SCOPED_TRACE(version);
            std::string first(PREFIX), second(PREFIX);
            first.append("\0\x2a\x01\x02"sv);
            second.append("\0\x2b\x03\x04"sv);
            if (version >= 417) {
                first.push_back('\x01');
                second.push_back('\0');
            }
            if (version < 418) {
                // The obsolete root byte may be nonzero; neither value is a payload tag.
                first.push_back('\xa5');
                second.push_back('\x7f');
            } else {
                first.append("\x01\xff\xff\xff\xfd\0\0\x01\x90"sv);
                second.push_back('\0');
            }

            auto checkTile = [&](ServerTile const& tile, bool isFirst) {
                EXPECT_EQ(tile.foreground, EMPTY_MATERIAL_ID);
                EXPECT_EQ(tile.foregroundHueShift, 0x11);
                EXPECT_EQ(tile.foregroundModHueShift, 0x12);
                EXPECT_EQ(tile.background, NULL_MATERIAL_ID);
                EXPECT_EQ(tile.backgroundColorVariant, 3);
                EXPECT_EQ(tile.backgroundHueShift, 0x21);
                EXPECT_EQ(tile.collision, CollisionKind::Platform);
                EXPECT_EQ(tile.dungeonId, isFirst ? 42 : 43);
                EXPECT_EQ(tile.blockBiomeIndex, isFirst ? 1 : 3);
                EXPECT_EQ(tile.environmentBiomeIndex, isFirst ? 2 : 4);
                EXPECT_EQ(tile.biomeTransition, isFirst && version >= 417);
                auto expectedRoot =
                    isFirst && version == 418 ? std::optional{Vec2I{-3, 400}} : std::nullopt;
                EXPECT_EQ(tile.rootSource, expectedRoot);
            };

            auto records = first + second;
            DataStreamExternalBuffer consecutive{std::span<char const>(records)};
            ServerTile reused;
            reused.rootSource = Vec2I{8, 9};
            reused.biomeTransition = true;
            DataStreamBuffer rewritten;
            for (bool isFirst : {true, false}) {
                reused.collisionCacheDirty = false;
                ASSERT_TRUE(reused.read(consecutive, version));
                checkTile(reused, isFirst);
                EXPECT_TRUE(reused.collisionCacheDirty);
                if (version == 418)
                    ASSERT_TRUE(reused.write(rewritten));
            }
            EXPECT_EQ(consecutive.remaining(), 0u);
            if (version == 418)
                EXPECT_TRUE(std::ranges::equal(rewritten.span(), records));

            DataStreamBuffer sectorBytes;
            ASSERT_TRUE(sectorBytes.vuwrite(SectorGenerationLevel::None));
            ASSERT_TRUE(sectorBytes.vuwrite(version));
            ASSERT_TRUE(sectorBytes.write_data(std::span<char const>(records)));
            for (std::size_t i = 2; i < WORLD_SECTOR_SIZE * WORLD_SECTOR_SIZE; ++i)
                ASSERT_TRUE(sectorBytes.write_data(std::span<char const>(first)));
            auto bytes = sectorBytes.span();
            for (bool truncated : {false, true}) {
                SCOPED_TRACE(truncated);
                auto payload = truncated ? bytes.first(bytes.size() - 1) : bytes;
                auto compressed = compress(ByteArray(payload));
                ASSERT_TRUE(compressed) << compressed.error().what();
                (*chunks)[key] = std::move(*compressed);
                auto storage = WorldStorage::create(WorldServices(root), *chunks, generator);
                ASSERT_TRUE(storage) << storage.error().what();
                auto close = make_scope_exit([&] { EXPECT_TRUE((*storage)->close()); });
                auto loaded = (*storage)->load_sector(sector);
                auto tiles = (*storage)->tile_array()->sector_array(sector);
                if (truncated) {
                    EXPECT_FALSE(loaded);
                    EXPECT_FALSE(tiles);
                } else {
                    ASSERT_TRUE(loaded) << loaded.error().what();
                    ASSERT_TRUE(tiles);
                    checkTile(tiles->get()(0, 0), true);
                    checkTile(tiles->get()(1, 0), false);
                    checkTile(tiles->get()(WORLD_SECTOR_SIZE - 1, WORLD_SECTOR_SIZE - 1), true);
                }
            }
        }
    });

std::expected<bool, StarException> drain_storage_save(WorldStorage& storage) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    do {
        auto drained = storage.poll_save();
        if (!drained || *drained)
            return drained;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

const GameTestRegistration TILE_SECTOR_PERSISTENCE(
    "WorldStoragePersistence", "SyncExportAndClosePreserveTileSectorBytes", [](GameTest& fixture) {
        auto& root = fixture.root();
        constexpr Vec2U SIZE{WORLD_SECTOR_SIZE + 2, WORLD_SECTOR_SIZE + 2};
        WorldStorage::Sector const sector{1, 1};
        auto worldFile = File::ephemeral_file(root.random());
        ASSERT_TRUE(worldFile) << worldFile.error().what();
        auto world = WorldServer::create(root, SIZE, std::move(*worldFile));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto generator = std::make_shared<WorldGenerator>(**world);

        auto file = File::temporary_file(root.random());
        ASSERT_TRUE(file) << file.error().what();
        auto path = (*file)->file_name();
        auto removeFile = make_scope_exit([&] { EXPECT_TRUE(File::remove(path)); });
        auto created = WorldStorage::create(WorldServices(root), SIZE, std::move(*file), generator);
        ASSERT_TRUE(created) << created.error().what();
        auto& storage = **created;
        auto closeStorage = make_scope_exit([&] { EXPECT_TRUE(storage.close()); });
        ASSERT_TRUE(storage.load_sector(sector));
        auto tiles = storage.tile_array()->sector_array(sector);
        ASSERT_TRUE(tiles);
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        auto liquids = root.content().get<LiquidsDatabase>();
        ASSERT_TRUE(liquids) << liquids.error().what();
        auto water = (*liquids)->liquid_id("water");
        ASSERT_TRUE(water) << water.error().what();
        tiles->get()(0, 1).foreground = *dirt;
        tiles->get()(0, 1).liquid = LiquidStore::endless(*water, 2.0f);
        tiles->get()(1, 0).background = *dirt;
        tiles->get()(1, 0).dungeonId = 41;
        tiles->get()(1, 1).biomeTransition = true;

        DataStreamBuffer keyStream;
        ASSERT_TRUE(keyStream.cwrite<std::uint8_t>(1));  // Tile sector record.
        ASSERT_TRUE(keyStream.cwrite<std::uint16_t>(sector[0]));
        ASSERT_TRUE(keyStream.cwrite<std::uint16_t>(sector[1]));
        auto key = keyStream.take_data();
        auto encode = [](WorldStorage::TileArray const& block, ByteArray& bytes) {
            DataStreamBuffer stream;
            ASSERT_TRUE(stream.vuwrite(SectorGenerationLevel::None));
            ASSERT_TRUE(stream.vuwrite(ServerTile::CURRENT_SERIALIZATION_VERSION));
            // Even clipped sectors persist their full backing block, in row order.
            for (std::size_t y = 0; y < WORLD_SECTOR_SIZE; ++y)
                for (std::size_t x = 0; x < WORLD_SECTOR_SIZE; ++x)
                    ASSERT_TRUE(block(x, y).write(stream));
            auto compressed = compress(stream.take_data());
            ASSERT_TRUE(compressed) << compressed.error().what();
            bytes = std::move(*compressed);
        };
        auto expectBytes = [&](WorldChunks const& chunks, ByteArray const& bytes,
                               std::string_view phase) {
            SCOPED_TRACE(phase);
            auto found = chunks.find(key);
            ASSERT_NE(found, chunks.end());
            ASSERT_TRUE(found->second);
            EXPECT_EQ(*found->second, bytes);
        };
        auto expectDisk = [&](ByteArray const& bytes, std::string_view phase) {
            auto saved = WorldStorage::get_world_chunks_from_file(root.logger(), path);
            ASSERT_TRUE(saved) << saved.error().what();
            expectBytes(*saved, bytes, phase);
        };

        ByteArray committed;
        ASSERT_NO_FATAL_FAILURE(encode(tiles->get(), committed));
        ASSERT_TRUE(storage.sync());
        ASSERT_NO_FATAL_FAILURE(expectDisk(committed, "sync"));

        tiles->get()(1, 0).dungeonId = 47;
        ASSERT_NO_FATAL_FAILURE(encode(tiles->get(), committed));
        ASSERT_TRUE(storage.request_save());
        tiles->get()(1, 0).dungeonId = 52;
        ByteArray exported;
        ASSERT_NO_FATAL_FAILURE(encode(tiles->get(), exported));
        auto chunks = storage.read_chunks();
        ASSERT_TRUE(chunks) << chunks.error().what();
        ASSERT_NO_FATAL_FAILURE(expectBytes(*chunks, exported, "export"));
        ASSERT_NO_FATAL_FAILURE(expectDisk(committed, "disk after uncommitted export"));

        ASSERT_TRUE(storage.request_save());
        tiles->get()(1, 0).dungeonId = 57;
        ASSERT_NO_FATAL_FAILURE(encode(tiles->get(), committed));
        ASSERT_TRUE(storage.sync());
        ASSERT_NO_FATAL_FAILURE(expectDisk(committed, "sync after autosave"));

        tiles->get()(1, 0).dungeonId = 59;
        ASSERT_TRUE(storage.request_save());
        tiles->get()(1, 0).dungeonId = 63;
        ByteArray closed;
        ASSERT_NO_FATAL_FAILURE(encode(tiles->get(), closed));
        ASSERT_TRUE(storage.close());
        ASSERT_NO_FATAL_FAILURE(expectDisk(closed, "close"));

        auto reopenedFile = File::open(path, IOMode::ReadWrite);
        ASSERT_TRUE(reopenedFile) << reopenedFile.error().what();
        auto reopened =
            WorldStorage::create(WorldServices(root), std::move(*reopenedFile), generator);
        ASSERT_TRUE(reopened) << reopened.error().what();
        auto closeReopened = make_scope_exit([&] { EXPECT_TRUE((*reopened)->close()); });
        ASSERT_TRUE((*reopened)->load_sector(sector));
        auto restored = (*reopened)->read_chunks();
        ASSERT_TRUE(restored) << restored.error().what();
        expectBytes(*restored, closed, "reopen");
    });

// Real file IO with targeted one-shot faults; every read, decompression, database
// transaction and recovery step still uses the production WorldStorage path.
struct StorageFaultFile : File {
    using File::File;

    bool failNextRead = false;
    bool failNextWriteAbsolute = false;
    struct WriteGate {
        std::binary_semaphore entered{0};
        std::binary_semaphore resume{0};
    };
    std::optional<std::reference_wrapper<WriteGate>> nextWriteGate;

    [[nodiscard]] std::expected<std::size_t, StarException> read(std::span<char> data) override {
        if (failNextRead) {
            failNextRead = false;
            return std::unexpected(IOException("Injected storage read failure"));
        }
        return File::read(data);
    }

    [[nodiscard]] std::expected<std::size_t, StarException>
    read_absolute(StreamOffset position, std::span<char> data) override {
        if (failNextRead) {
            failNextRead = false;
            return std::unexpected(IOException("Injected storage read failure"));
        }
        return File::read_absolute(position, data);
    }

    [[nodiscard]] std::expected<std::size_t, StarException>
    write_absolute(StreamOffset position, std::span<char const> data) override {
        if (auto gate = std::exchange(nextWriteGate, std::nullopt)) {
            gate->get().entered.release();
            if (!gate->get().resume.try_acquire_for(std::chrono::seconds(5)))
                return std::unexpected(IOException("Owner blocked on autosave IO"));
        }
        if (failNextWriteAbsolute) {
            failNextWriteAbsolute = false;
            return std::unexpected(IOException("Injected storage block write failure"));
        }
        return File::write_absolute(position, data);
    }
};

std::unique_ptr<StorageFaultFile> open_storage_fault_file(String const& path) {
    auto device = std::make_unique<StorageFaultFile>(path);
    auto opened = device->open(IOMode::ReadWrite);
    if (!opened) {
        ADD_FAILURE() << opened.error().what();
        return {};
    }
    return device;
}

const GameTestRegistration STORAGE_AUTOSAVE(
    "WorldStoragePersistence", "AutosaveCoalescesEditsWhileWriteIsBlocked", [](GameTest& fixture) {
        auto& root = fixture.root();
        WorldServices services(root);
        constexpr Vec2U SIZE{500, 160};
        WorldStorage::Sector const sector{1, 0};
        auto worldFile = File::ephemeral_file(root.random());
        ASSERT_TRUE(worldFile) << worldFile.error().what();
        auto world = WorldServer::create(root, SIZE, std::move(*worldFile));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto generator = std::make_shared<WorldGenerator>(**world);

        auto file = File::temporary_file(root.random());
        ASSERT_TRUE(file) << file.error().what();
        auto path = (*file)->file_name();
        ASSERT_TRUE((*file)->close());
        auto removeFile = make_scope_exit([&] { EXPECT_TRUE(File::remove(path)); });
        auto& pressure = services.execution.world_budget();
        auto initialBytes = pressure.resident_bytes();
        auto initialIo = pressure.pending_io();
        auto checkReleased = make_scope_exit([&] {
            EXPECT_EQ(pressure.pending_io(), initialIo);
            EXPECT_EQ(pressure.resident_bytes(), initialBytes);
        });
        StorageFaultFile::WriteGate gate;
        auto device = open_storage_fault_file(path);
        ASSERT_TRUE(device);
        auto& fault = *device;
        auto created = WorldStorage::create(services, SIZE, std::move(device), generator);
        ASSERT_TRUE(created) << created.error().what();
        auto& storage = **created;
        auto closeStorage = make_scope_exit([&] { EXPECT_TRUE(storage.close()); });
        ASSERT_TRUE(storage.load_sector(sector));
        auto tiles = storage.tile_array()->sector_array(sector);
        ASSERT_TRUE(tiles);
        auto& tile = tiles->get()(0, 0);
        tile.dungeonId = 11;
        EXPECT_GE(pressure.resident_bytes(), initialBytes + sizeof(WorldStorage::TileArray));
        ASSERT_TRUE(storage.sync());
        auto cachedBytes = pressure.resident_bytes();
        auto baseline = WorldStorage::get_world_chunks_from_file(root.logger(), path);
        ASSERT_TRUE(baseline) << baseline.error().what();

        {
            // Charge a second world's working set without allocating it. A
            // pressured transaction must still survive edits and commit in order.
            WorldPressure::Reservation otherWorld(pressure, 512u << 20);
            ASSERT_TRUE(pressure.memory_pressure());
            auto unblock = make_scope_exit([&] { gate.resume.release(); });
            fault.nextWriteGate = gate;
            tile.dungeonId = 22;
            ASSERT_TRUE(storage.request_save());
            ASSERT_TRUE(gate.entered.try_acquire_for(std::chrono::seconds(5)));
            EXPECT_EQ(pressure.pending_io(), initialIo + 1);
            EXPECT_GT(pressure.resident_bytes(), cachedBytes + (512u << 20));
            tile.dungeonId = 33;
            ASSERT_TRUE(storage.request_save());
            // Revert to the previously committed value. Comparing against the
            // pre-save baseline instead of the in-flight revision loses this edit.
            tile.dungeonId = 11;
            ASSERT_TRUE(storage.request_save());
            auto pending = storage.poll_save();
            ASSERT_TRUE(pending) << pending.error().what();
            EXPECT_FALSE(*pending);
        }
        auto drained = drain_storage_save(storage);
        ASSERT_TRUE(drained) << drained.error().what();
        ASSERT_TRUE(*drained);
        EXPECT_EQ(pressure.pending_io(), initialIo);
        // Inspect disk before close can mask a dropped follow-up transaction.
        auto saved = WorldStorage::get_world_chunks_from_file(root.logger(), path);
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(*saved, *baseline);

        // Only metadata changes. Reopen before shutdown; a subsequent unchanged
        // request must not even attempt a block write.
        VersionedJson metadata{"test", 1, Json("new metadata"), {}};
        ASSERT_TRUE(storage.request_save(metadata));
        ASSERT_TRUE(drain_storage_save(storage));
        auto reopenedFile = File::open(path, IOMode::ReadWrite);
        ASSERT_TRUE(reopenedFile) << reopenedFile.error().what();
        auto opened = WorldStorage::create(services, std::move(*reopenedFile), generator);
        ASSERT_TRUE(opened) << opened.error().what();
        auto restored = (*opened)->world_metadata();
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(restored->content, metadata.content);
        opened->reset();

        fault.failNextWriteAbsolute = true;
        ASSERT_TRUE(storage.request_save(metadata));
        auto unchanged = drain_storage_save(storage);
        ASSERT_TRUE(unchanged) << unchanged.error().what();
        EXPECT_TRUE(fault.failNextWriteAbsolute);
        fault.failNextWriteAbsolute = false;
    });

const GameTestRegistration STORAGE_FAULT_RECOVERY(
    "WorldStoragePersistence", "ReadDecompressWriteFaultsRollbackAndReopen", [](GameTest& fixture) {
        auto& root = fixture.root();
        WorldServices services(root);
        constexpr Vec2U SIZE{500, 160};
        WorldStorage::Sector const sector{1, 0};

        auto worldFile = File::ephemeral_file(root.random());
        ASSERT_TRUE(worldFile) << worldFile.error().what();
        auto world = WorldServer::create(root, SIZE, std::move(*worldFile));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto generator = std::make_shared<WorldGenerator>(**world);

        auto file = File::temporary_file(root.random());
        ASSERT_TRUE(file) << file.error().what();
        auto path = (*file)->file_name();
        ASSERT_TRUE((*file)->close());
        auto removeFile = make_scope_exit([&] { EXPECT_TRUE(File::remove(path)); });

        {
            auto device = open_storage_fault_file(path);
            ASSERT_TRUE(device);
            auto created = WorldStorage::create(services, SIZE, std::move(device), generator);
            ASSERT_TRUE(created) << created.error().what();
            auto storage = std::move(*created);
            auto close = make_scope_exit([&] { EXPECT_TRUE(storage->close()); });
            ASSERT_TRUE(storage->load_sector(sector));
            auto tiles = storage->tile_array()->sector_array(sector);
            ASSERT_TRUE(tiles);
            tiles->get()(0, 0).dungeonId = 11;
            ASSERT_TRUE(storage->sync());
        }

        // A failed read during database open reports the error without damaging
        // the already committed file.
        {
            auto device = open_storage_fault_file(path);
            ASSERT_TRUE(device);
            device->failNextRead = true;
            auto failed = WorldStorage::create(services, std::move(device), generator);
            ASSERT_FALSE(failed);
            EXPECT_NE(std::string_view(failed.error().what()).find("Injected storage read failure"),
                      std::string_view::npos);
        }

        // Each attempt must reopen the last committed revision, including
        // after an asynchronous error collected by poll or an explicit barrier.
        enum class FailurePath { Sync, Poll, Barrier };
        for (auto pathKind : {FailurePath::Sync, FailurePath::Poll, FailurePath::Barrier}) {
            SCOPED_TRACE(static_cast<int>(pathKind));
            auto device = open_storage_fault_file(path);
            ASSERT_TRUE(device);
            auto& fault = *device;
            auto opened = WorldStorage::create(services, std::move(device), generator);
            ASSERT_TRUE(opened) << opened.error().what();
            auto storage = std::move(*opened);
            ASSERT_TRUE(storage->load_sector(sector));
            auto tiles = storage->tile_array()->sector_array(sector);
            ASSERT_TRUE(tiles);
            ASSERT_EQ(tiles->get()(0, 0).dungeonId, 11);
            tiles->get()(0, 0).dungeonId = 22;
            fault.failNextWriteAbsolute = true;
            if (pathKind != FailurePath::Sync)
                ASSERT_TRUE(storage->request_save());
            auto expectFailure = [](auto const& result) {
                ASSERT_FALSE(result);
                EXPECT_NE(std::string_view(result.error().what())
                              .find("Injected storage block write failure"),
                          std::string_view::npos);
            };
            if (pathKind == FailurePath::Poll)
                expectFailure(drain_storage_save(*storage));
            else
                expectFailure(storage->sync());
            EXPECT_TRUE(storage->close());
        }
        {
            auto reopenedFile = File::open(path, IOMode::ReadWrite);
            ASSERT_TRUE(reopenedFile) << reopenedFile.error().what();
            auto opened = WorldStorage::create(services, std::move(*reopenedFile), generator);
            ASSERT_TRUE(opened) << opened.error().what();
            auto storage = std::move(*opened);
            ASSERT_TRUE(storage->load_sector(sector));
            auto tiles = storage->tile_array()->sector_array(sector);
            ASSERT_TRUE(tiles);
            EXPECT_EQ(tiles->get()(0, 0).dungeonId, 11);
            tiles->get()(0, 0).dungeonId = 33;
            ASSERT_TRUE(storage->sync());
            ASSERT_TRUE(storage->close());
        }

        // Corrupt stored compressed tile data and verify demand load fails closed.
        DataStreamBuffer keyStream;
        ASSERT_TRUE(keyStream.cwrite<std::uint8_t>(1));
        ASSERT_TRUE(keyStream.cwrite<std::uint16_t>(sector[0]));
        ASSERT_TRUE(keyStream.cwrite<std::uint16_t>(sector[1]));
        auto key = keyStream.take_data();
        auto saved = WorldStorage::get_world_chunks_from_file(root.logger(), path);
        ASSERT_TRUE(saved) << saved.error().what();
        auto found = saved->find(key);
        ASSERT_NE(found, saved->end());
        ASSERT_TRUE(found->second);
        auto intact = *found->second;
        auto corruptWrite =
            WorldStorage::apply_world_chunks_update_to_file(root.logger(), path,
                                                            WorldChunks{
                                                                {key, ByteArray::from_string(
                                                                          "not compressed")}});
        ASSERT_TRUE(corruptWrite) << corruptWrite.error().what();
        {
            auto corruptFile = File::open(path, IOMode::ReadWrite);
            ASSERT_TRUE(corruptFile) << corruptFile.error().what();
            auto corrupt = WorldStorage::create(services, std::move(*corruptFile), generator);
            ASSERT_TRUE(corrupt) << corrupt.error().what();
            EXPECT_FALSE((*corrupt)->load_sector(sector));
            EXPECT_TRUE((*corrupt)->close());
        }

        // Repairing the stored chunk restores loading and the committed tile.
        auto repair = WorldStorage::apply_world_chunks_update_to_file(root.logger(), path,
                                                                      WorldChunks{{key, intact}});
        ASSERT_TRUE(repair) << repair.error().what();
        auto repairedFile = File::open(path, IOMode::ReadWrite);
        ASSERT_TRUE(repairedFile) << repairedFile.error().what();
        auto repaired = WorldStorage::create(services, std::move(*repairedFile), generator);
        ASSERT_TRUE(repaired) << repaired.error().what();
        ASSERT_TRUE((*repaired)->load_sector(sector));
        auto restoredTiles = (*repaired)->tile_array()->sector_array(sector);
        ASSERT_TRUE(restoredTiles);
        EXPECT_EQ(restoredTiles->get()(0, 0).dungeonId, 33);
        ASSERT_TRUE((*repaired)->close());
    });

void close_with_queued_prefetch(GameTest& fixture, ExecutionDomain blocked) {
    auto& root = fixture.root();
    WorldServices services(root);
    constexpr Vec2U SIZE{500, 160};
    WorldStorage::Sector const active{1, 0}, pending{10, 0};

    auto worldFile = File::ephemeral_file(root.random());
    ASSERT_TRUE(worldFile) << worldFile.error().what();
    auto world = WorldServer::create(root, SIZE, std::move(*worldFile));
    ASSERT_TRUE(world) << world.error().what();
    auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
    auto generator = std::make_shared<WorldGenerator>(**world);

    auto file = File::temporary_file(root.random());
    ASSERT_TRUE(file) << file.error().what();
    auto path = (*file)->file_name();
    ASSERT_TRUE((*file)->close());
    auto removeFile = make_scope_exit([&] { EXPECT_TRUE(File::remove(path)); });
    auto device = open_storage_fault_file(path);
    ASSERT_TRUE(device);
    auto created = WorldStorage::create(services, SIZE, std::move(device), generator);
    ASSERT_TRUE(created) << created.error().what();
    auto storage = std::move(*created);
    auto closeStorage = make_scope_exit([&] { EXPECT_TRUE(storage->close()); });

    // Force the demand fallback to read persisted data rather than create
    // a default sector. Neither speculative cancellation nor a late result
    // may replace the committed tile.
    ASSERT_TRUE(storage->load_sector(pending));
    {
        auto tiles = storage->tile_array()->sector_array(pending);
        ASSERT_TRUE(tiles);
        tiles->get()(1, 0).dungeonId = 73;
    }
    ASSERT_TRUE(storage->unload_all(true));
    ASSERT_TRUE(storage->sync());
    ASSERT_EQ(storage->sector_load_level(pending), SectorLoadLevel::None);

    // Partially generate the front sector so a later prefetch loop skips it
    // (it has a load level) while pre-reading the second queued sector.
    ASSERT_TRUE(storage->queue_sector_activation(active));
    ASSERT_TRUE(storage->generate_queue(1));
    EXPECT_EQ(storage->sector_generation_level(active).value_or(SectorGenerationLevel::None),
              SectorGenerationLevel::BaseTiles);
    ASSERT_NE(storage->sector_load_level(active), SectorLoadLevel::None);
    EXPECT_EQ(storage->sector_generation_level(pending).value_or(SectorGenerationLevel::None),
              SectorGenerationLevel::None);
    ASSERT_TRUE(storage->queue_sector_activation(pending));
    ASSERT_TRUE(storage->queue_sector_activation(active));

    // Either block the read, or leave exactly one IO lane to run the
    // read and a FIFO fence while the decode pool is occupied.
    auto io = services.execution.scheduler(ExecutionDomain::Io);
    auto cpu = services.execution.scheduler();
    auto pool = services.execution.workers();
    ASSERT_TRUE(io && cpu && pool);
    std::counting_semaphore<> entered{0};
    std::latch release{1};
    ExecutionScope diskBlockers(*io), cpuBlockers(*cpu);
    auto occupy = [&](std::stop_token) -> ExecutionResult {
        entered.release();
        release.wait();
        return ExecutionStatus::Succeeded;
    };
    auto unblock = make_scope_exit([&] {
        release.count_down();
        (void)diskBlockers.join();
        (void)cpuBlockers.join();
    });
    diskBlockers.submit(occupy);
    auto count = blocked == ExecutionDomain::Io ? 1u : pool->get().worker_count();
    for (std::size_t i = 0; i < count; ++i)
        (blocked == ExecutionDomain::Io ? diskBlockers : cpuBlockers).submit(occupy);
    for (std::size_t i = 0; i <= count; ++i)
        ASSERT_TRUE(entered.try_acquire_for(std::chrono::seconds(5)));

    ASSERT_TRUE(storage->generate_queue(1));
    EXPECT_EQ(storage->sector_generation_level(pending).value_or(SectorGenerationLevel::None),
              SectorGenerationLevel::None);

    if (blocked == ExecutionDomain::Cpu) {
        std::binary_semaphore passed{0};
        ExecutionScope fence(*io);
        fence.submit([&](std::stop_token) -> ExecutionResult {
            passed.release();
            return ExecutionStatus::Succeeded;
        });
        if (!passed.try_acquire_for(std::chrono::seconds(5))) {
            unblock.release();
            release.count_down();
            FAIL() << "Disk worker waited for a blocked decoder";
        }
        ASSERT_TRUE(fence.join());
    }
    // A demand read must not wait for either stage. An outstanding
    // speculative job still owns its memory until the worker retires.
    auto reserved = [&] {
        return services.execution.world_budget().resident_bytes() -
               storage->tile_array()->loaded_sector_count() * sizeof(WorldStorage::TileArray);
    };
    auto beforeDemand = reserved();
    auto demand = std::async(std::launch::async, [&] { return storage->load_sector(pending); });
    if (demand.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        unblock.release();
        release.count_down();
        demand.wait();
        FAIL() << "Demand load waited for the occupied worker pool";
    }
    auto loaded = demand.get();
    ASSERT_TRUE(loaded) << loaded.error().what();
    EXPECT_EQ(storage->sector_load_level(pending), SectorLoadLevel::Loaded);
    EXPECT_EQ(reserved(), beforeDemand);
    {
        auto tiles = storage->tile_array()->sector_array(pending);
        ASSERT_TRUE(tiles);
        EXPECT_EQ(tiles->get()(1, 0).dungeonId, 73);
    }

    std::latch started{1};
    auto closed = std::async(std::launch::async, [&] {
        started.count_down();
        return storage->close();
    });
    started.wait();
    EXPECT_EQ(closed.wait_for(std::chrono::milliseconds(50)), std::future_status::timeout);
    unblock.release();
    release.count_down();
    EXPECT_TRUE(diskBlockers.join());
    EXPECT_TRUE(cpuBlockers.join());
    auto result = closed.get();
    EXPECT_TRUE(result) << result.error().what();
}

const GameTestRegistration CLOSE_DRAINS_QUEUED_PREFETCH(
    "WorldStoragePersistence", "CloseDrainsQueuedPrefetchDuringWorldShutdown",
    [](GameTest& fixture) { close_with_queued_prefetch(fixture, ExecutionDomain::Io); });

const GameTestRegistration CLOSE_DRAINS_QUEUED_DECODE(
    "WorldStoragePersistence", "DemandBypassesQueuedDecodeAndCloseDrainsIt",
    [](GameTest& fixture) { close_with_queued_prefetch(fixture, ExecutionDomain::Cpu); });
}  // namespace

const GameTestRegistration COORDINATOR_FOOTPRINTS(
    "WorldSnapshot", "CombatPositionsRespectGroundAndPartialImmersion", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto server = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto& world = **server;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region({0, 15, 128, 17}));
        for (int x : {127, 0, 1, 2}) {
            auto ground = world.modify_server_tile({x, 15});
            auto body = world.modify_server_tile({x, 16});
            ASSERT_TRUE(ground && *ground && body && *body);
            (*ground)->get().collision = x == 1 ? CollisionKind::None : CollisionKind::Platform;
            (*body)->get().collision = x == 2 ? CollisionKind::Block : CollisionKind::None;
            (*body)->get().liquid = x == 0 ? LiquidStore{1, 0.25f, 0, false} : LiquidStore{};
        }
        auto lua = LuaRoot::create(root);
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context("/stagehands/coordinator/npccombat.lua");
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_world_callbacks(root.spatial_logger(), world);
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(context->set_callbacks("world", *callbacks));
        auto filters = context->eval<bool>(R"(
            local ground = {0, 15, 1, 16}
            local collision = world.rectTileCollision
            local kinds = setmetatable({[3] = "Block", extra = "pLaTfOrM"}, {
              __index = function() error("unexpected lookup") end,
              __pairs = function() error("unexpected pairs") end
            })
            assert(collision(ground, kinds))
            kinds.extra = false
            assert(not pcall(collision, ground, kinds))
            kinds.extra = "Block"
            return not collision(ground, kinds) and not collision(ground, {})
        )");
        ASSERT_TRUE(filters) << filters.error().what();
        EXPECT_TRUE(*filters);
        auto checked = context->eval<bool>(R"(
            local bounds = {-0.5, 0, 0.5, 1}
            local function check(x, avoid)
              return validAttackPosition({x,16}, bounds, avoid)
            end
            local wet = {127.5,16,128.5,17}
            assert(not world.rectTileSupported(wet, 0.125))
            assert(world.rectTileSupported(wet, 0.126))
            assert(not world.rectTileSupported({0,16,0,17}))
            assert(not world.rectTileSupported({0,16,math.huge,17}))
            for x = 126, 130, 0.25 do
              for y = 15.75, 16.5, 0.25 do
                local body = {x,y,x+1,y+1}
                local floor = {x,y-1,x+1,y}
                local allowed = not world.rectTileCollision(body, {"Null","Block"})
                  and world.rectTileCollision(floor, {"Null","Block","Dynamic","Platform"})
                local liquid = world.liquidAt(body)
                assert(world.rectTileSupported(body) == allowed)
                assert(world.rectTileSupported(body, 0.1) ==
                  (allowed and (not liquid or liquid[2] < 0.1)))
              end
            end
            -- A quarter of the footprint across the seam is wet, then half.
            return check(127.75, true) and not check(128, true) and check(128, false)
              and not check(1.5, false) and not check(2.5, true)
        )");
        ASSERT_TRUE(checked) << checked.error().what();
        EXPECT_TRUE(*checked);
    });

const GameTestRegistration LIQUID_ALONG_LINE(
    "WorldSnapshot", "LuaLiquidAlongLineMatchesRegionalSampling", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto server = WorldServer::create(root, Vec2U{128, 128}, std::move(*storage));
        ASSERT_TRUE(server) << server.error().what();
        auto& world = **server;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region({0, 16, 128, 17}));

        auto setLiquid = [&](int x, LiquidId id, float level) {
            auto tile = world.modify_server_tile({x, 16});
            ASSERT_TRUE(tile && *tile);
            (*tile)->get().liquid = LiquidStore{id, level, 0.0f, false};
        };
        setLiquid(126, EMPTY_LIQUID_ID, 0.0f);
        setLiquid(127, 2, 0.5f);
        setLiquid(0, 3, 1.5f);
        setLiquid(1, 3, -0.0f);
        setLiquid(2, 4, 0.25f);
        setLiquid(3, 3, 0.0f);
        setLiquid(4, 3, -0.25f);
        setLiquid(5, EMPTY_LIQUID_ID, 0.5f);
        // Give the second tile of the rounded, two-wide query a different liquid.
        setLiquid(6, 2, 1.0f);
        setLiquid(7, 3, 1.0f);

        auto lua = LuaRoot::create(root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_world_callbacks(root.spatial_logger(), world);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("world", *callbacks));
        auto checked = context->eval<bool>(R"LUA(
            local function expect(start, finish, expected)
                local levels = world.liquidAlongLine(start, finish)
                assert(#levels == #expected, "wrong number of wet cells")
                for i, sample in ipairs(levels) do
                    local position, liquid = sample[1], sample[2]
                    local x, y = position[1], position[2]
                    local wanted = expected[i]
                    assert(x == wanted[1] and y == 16, "wrong unwrapped cell")
                    assert(liquid[1] == wanted[2] and liquid[2] == wanted[3], "wrong liquid")
                    local region = world.liquidAt({x, y, x + 1, y + 1})
                    assert(region[1] == liquid[1] and region[2] == liquid[2], "region differs")
                end
            end
            expect({126.25, 16.25}, {2.25, 16.25}, {{127, 2, 0.5}, {128, 3, 1}, {130, 4, 0.25}})
            expect({1.25, 16.25}, {126.25, 16.25}, {{0, 3, 1}, {-1, 2, 0.5}})
            expect({-0.0, 16.25}, {5.25, 16.25}, {{0, 3, 1}, {2, 4, 0.25}})
            expect({0, -1}, {2, -1}, {})
            expect({16777216, 16.25}, {16777216, 16.25}, {})
            expect({16777222, 16.25}, {16777222, 16.25}, {{16777222, 2, 1}})
            return true
        )LUA");
        ASSERT_TRUE(checked) << checked.error().what();
        EXPECT_TRUE(*checked);
    });

namespace {
Json splash_config() {
    return JsonObject{{"splashSpeedMin", 4},
                      {"splashMinWaterLevel", 0.5f},
                      {"splashBottomSensor", JsonArray{-0.5f, 0}},
                      {"splashTopSensor", JsonArray{0, 0.5f}},
                      {"numSplashParticles", 3},
                      {"splashYVelocityFactor", 2},
                      {"splashParticle", JsonObject{{"type", "text"},
                                                    {"text", "splash"},
                                                    {"velocity", JsonArray{3, -9}},
                                                    {"timeToLive", 7}}},
                      {"splashParticleVariance", JsonObject{{"position", JsonArray{2, 1}},
                                                            {"velocity", JsonArray{1, 2}},
                                                            {"timeToLive", 3}}}};
}

const GameTestRegistration
    SPLASH_CONFIG_ERRORS("EntitySplashTest", "RejectsMalformedConfig", [](GameTest& fixture) {
        auto config = splash_config();
        for (auto const& [key, value] :
             JsonObject{{"splashSpeedMin", false},
                        {"splashMinWaterLevel", "bad"},
                        {"splashBottomSensor", JsonArray{1}},
                        {"splashTopSensor", false},
                        {"splashYVelocityFactor", "bad"},
                        {"splashParticle", false},
                        {"splashParticleVariance", JsonObject{{"type", "unknown"}}}}) {
            auto changed = config.set(key, value);
            ASSERT_TRUE(changed);
            EXPECT_FALSE(EntitySplashConfig::create(fixture.root(), *changed)) << key.utf8();
        }
        for (std::int64_t count :
             std::array<std::int64_t, 2>{-1, std::int64_t{std::numeric_limits<int>::max()} + 1}) {
            auto changed = config.set("numSplashParticles", count);
            ASSERT_TRUE(changed);
            EXPECT_FALSE(EntitySplashConfig::create(fixture.root(), *changed)) << count;
        }
    });

const GameTestRegistration SPLASH_WORLD_CASES(
    "EntitySplashTest", "WorldSensorsParticleOrderAndRandomStream", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto file = File::ephemeral_file(root.random());
        ASSERT_TRUE(file);
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*file));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        Vec2F position(1024.25f, 1024.75f);
        Vec2I bottom(1023, 1024), top(1024, 1025);
        ASSERT_TRUE(world.generate_region(RectI::with_size(bottom, Vec2I(4, 4))));
        auto database = root.content().get<LiquidsDatabase>();
        ASSERT_TRUE(database);
        auto water = (*database)->liquid_id("water");
        auto lava = (*database)->liquid_id("lava");
        ASSERT_TRUE(water && lava);
        auto config = EntitySplashConfig::create(root, splash_config());
        ASSERT_TRUE(config) << config.error().what();
        ASSERT_TRUE(world.set_liquid(bottom, *water, 0.75f, 1));
        ASSERT_TRUE(world.set_liquid(top, *lava, 0.25f, 1));
        constexpr std::uint64_t SEED = 31097;
        auto expectEmpty = [&](float speed) {
            root.random().seed(SEED);
            auto particles = config->generate_particles(position, {99, speed}, world);
            ASSERT_TRUE(particles) << particles.error().what();
            EXPECT_TRUE(particles->empty());
            EXPECT_EQ(root.random().next_u32(), RandomService(SEED).next_u32());
        };
        expectEmpty(3.99f);
        config->splashMinWaterLevel = 0.51f;
        expectEmpty(-4);
        config->splashMinWaterLevel = 0.5f;
        auto expectBatch = [&](float speed, LiquidId id) {
            root.random().seed(SEED);
            auto particles = config->generate_particles(position, {99, speed}, world);
            ASSERT_TRUE(particles) << particles.error().what();
            ASSERT_EQ(particles->size(), 3u);
            auto nextDraw = root.random().next_u32();
            RandomService reference(SEED);
            for (unsigned i = 0; i < 3 * 11; ++i)
                reference.uniform_float();
            EXPECT_EQ(nextDraw, reference.next_u32());
            root.random().seed(SEED);
            auto settings = (*database)->liquid_settings(id);
            ASSERT_TRUE(settings);
            for (auto const& particle : *particles) {
                auto expected = config->splashParticle;
                expected.position = position;
                expected.velocity = {3, std::fabs(speed) * 2};
                expected.color = Color::rgba(settings->get().liquidColor);
                expected.apply_variance(root, config->splashParticleVariance);
                auto expectedJson = expected.to_json();
                auto actualJson = particle.to_json();
                ASSERT_TRUE(expectedJson && actualJson);
                EXPECT_EQ(*actualJson, *expectedJson);
            }
        };
        expectBatch(4, *water);
        expectBatch(-4, *water);
        config->splashTopSensor = config->splashBottomSensor;
        expectEmpty(4);
        config->splashMinWaterLevel = 0;
        auto zeroVariance = Particle::create(root, JsonObject{});
        ASSERT_TRUE(zeroVariance);
        config->splashParticleVariance = std::move(*zeroVariance);
        expectBatch(4, *water);
        config->numSplashParticles = 0;
        expectEmpty(4);
        config->numSplashParticles = 3;
        ASSERT_TRUE(world.set_liquid(bottom, EMPTY_LIQUID_ID, 0, 0));
        expectEmpty(4);
        config->splashTopSensor = {0, 0.5f};
        config->splashMinWaterLevel = -0.25f;
        expectBatch(4, *lava);
        auto unknown = std::numeric_limits<LiquidId>::max();
        ASSERT_FALSE((*database)->is_valid_liquid_id(unknown));
        ASSERT_TRUE(world.set_liquid(bottom, unknown, 1, 1));
        auto failed = config->generate_particles(position, {0, 4}, world);
        EXPECT_FALSE(failed);
    });

struct LiquidCallbackFailureTag {
    static constexpr std::string_view name() {
        return "LiquidCallbackFailure";
    }
};
using LiquidCallbackFailure = StarError<LiquidCallbackFailureTag, StarException>;

std::expected<std::shared_ptr<Assets>, StarException>
open_liquid_fixture_assets(GameTest& fixture, String const& directory, Logger& logger) {
    auto preload = File::write_file(String("[]"), File::relative_to(directory, "preload.config"));
    if (!preload)
        return std::unexpected(std::move(preload.error()));
    Assets::Settings settings{};
    settings.workerPoolSize = 1;
    settings.assetTimeToLive = 10;
    return Assets::create(logger, fixture.root().random(), fixture.root().log_map(), settings,
                          {directory});
}

const GameTestRegistration LIQUID_BUCKET_CONFIG(
    "LiquidConfigTest", "RequiresFinitePositiveBucketSize", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto items = File::relative_to(*directory, "items");
        if (!fixture.check(bool(File::create_directories(items)),
                           "create bucket config asset directory"))
            return;
        auto path = File::relative_to(items, "defaultParameters.config");
        Logger logger;
        for (auto const& [value, valid] :
             std::array<std::pair<std::string_view, bool>, 7>{{{"0.75", true},
                                                               {"0", false},
                                                               {"-1", false},
                                                               {"1e-100", false},
                                                               {"1e100", false},
                                                               {"1e99999", false},
                                                               {R"("invalid")", false}}}) {
            if (!fixture.check(bool(File::write_file(String(R"({"liquidItems":{"bucketSize":)") +
                                                         String(value) + "}}",
                                                     path)),
                               "write bucket size config"))
                return;
            auto assets = open_liquid_fixture_assets(fixture, *directory, logger);
            if (!fixture.check(bool(assets),
                               assets ? "open bucket fixture assets" : assets.error().what()))
                return;
            auto loaded = load_liquid_bucket_size(**assets);
            if (valid)
                fixture.check(loaded && *loaded == 0.75f,
                              "preserve a valid fractional bucket size");
            else
                fixture.check(!loaded, Star::format("reject bucket size {}", value));
        }
    });

const GameTestRegistration LIQUID_MATERIAL_CONFIG(
    "LiquidConfigTest", "ConsumptionIsNonnegativeAndFitsFloat", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto tiles = File::relative_to(*directory, "tiles");
        if (!fixture.check(bool(File::create_directories(tiles)),
                           "create damage config asset directory") ||
            !fixture.check(bool(File::write_file(String("[]"),
                                                 File::relative_to(*directory,
                                                                   "metamaterials.config"))),
                           "write empty metamaterial list") ||
            !fixture.check(bool(File::write_file(String(
                                                     R"({"defaultFootstepSound":"/fixture.ogg"})"),
                                                 File::relative_to(*directory, "client.config"))),
                           "write default footstep configuration") ||
            !fixture.check(bool(File::write_file(String(
                                                     R"({"damageFactors":{},"damageRecovery":0})"),
                                                 File::relative_to(tiles, "defaultDamage.config"))),
                           "write material damage defaults"))
            return;
        auto particles = root.content().get<ParticleDatabase>();
        auto imageMetadata = root.content().get<ImageMetadataDatabase>();
        if (!fixture.check(particles && imageMetadata, "load material catalog dependencies"))
            return;
        auto withInteractions = [](String const& header, std::string_view second) {
            return header +
                   R"(,"liquidInteractions":[{"liquidId":1},{"liquidId":2,"consumeLiquid":)" +
                   String(second) + R"(},{"liquidId":3,"consumeLiquid":0.25}]})";
        };
        Logger logger;
        for (auto const& [material, mod] :
             std::array<std::pair<std::string_view, std::string_view>, 5>{
                 {{"0", "0"}, {"-0.25", "0"}, {"1e100", "0"}, {"0", "-0.25"}, {"0", "1e99999"}}}) {
            if (!fixture.check(
                    bool(File::write_file(
                        withInteractions(
                            R"({"materialId":1,"materialName":"fixture","category":"fixture")",
                            material),
                        File::relative_to(*directory, "fixture.material"))),
                    "write material reactions") ||
                !fixture
                     .check(bool(
                                File::
                                    write_file(withInteractions(R"({"modId":1,"modName":"fixture")",
                                                                mod),
                                               File::relative_to(*directory, "fixture.matmod"))),
                            "write material mod reactions"))
                return;
            auto assets = open_liquid_fixture_assets(fixture, *directory, logger);
            if (!fixture.check(bool(assets),
                               assets ? "open material fixture assets" : assets.error().what()))
                return;
            auto database = MaterialDatabase::create(**assets, **particles, **imageMetadata, logger,
                                                     root.random());
            if (material == "0" && mod == "0") {
                if (!fixture.check(bool(database), database ? "load valid material reactions"
                                                            : database.error().what()))
                    return;
                for (LiquidId id : {1, 2, 3}) {
                    auto materialRule = (*database)->liquid_material_interaction(id, 1);
                    auto modRule = (*database)->liquid_mod_interaction(id, 1);
                    float expected = id == 3 ? 0.25f : 0.0f;
                    fixture.check(materialRule && materialRule->consumeLiquid == expected,
                                  "preserve valid material consumption");
                    fixture.check(modRule && modRule->consumeLiquid == expected,
                                  "preserve valid mod consumption");
                }
            } else {
                fixture.check(!database && database.error().is<MaterialException>(),
                              Star::format("reject reaction amounts material={}, mod={}", material,
                                           mod));
            }
        }
    });

std::expected<std::shared_ptr<LiquidsDatabase>, StarException>
liquids_fixture(GameTest& fixture, String const& directory, Json const& config,
                std::initializer_list<std::pair<String, Json>> liquids = {}) {
    auto created = File::create_directories(directory);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto contents = config.print_json();
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    auto written = File::write_file(*contents, File::relative_to(directory, "liquids.config"));
    if (!written)
        return std::unexpected(std::move(written.error()));
    for (auto const& [filename, liquid] : liquids) {
        auto contents = liquid.print_json();
        if (!contents)
            return std::unexpected(std::move(contents.error()));
        auto written = File::write_file(*contents, File::relative_to(directory, filename));
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    Logger logger;
    auto assets = open_liquid_fixture_assets(fixture, directory, logger);
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto materials = fixture.root().content().get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    return LiquidsDatabase::create(**assets, **materials);
}

Json liquid_engine_config() {
    return JsonObject{{"lateralMoveFactor", 1},
                      {"spreadOverfillUpFactor", 2},
                      {"spreadOverfillLateralFactor", 3},
                      {"spreadOverfillDownFactor", 4},
                      {"pressureEqualizeFactor", 5},
                      {"pressureMoveFactor", 6},
                      {"maximumPressureLevelImbalance", 7},
                      {"minimumLivenPressureChange", 8},
                      {"minimumLivenLevelChange", 9},
                      {"minimumLiquidLevel", 10},
                      {"interactTransformationLevel", 11}};
}

const GameTestRegistration LIQUID_ENGINE_FIELDS(
    "LiquidsDatabaseTest", "RequiredFloatFieldsUseAssetConfiguration", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto engine = liquid_engine_config();
        auto valid = liquids_fixture(fixture, File::relative_to(*directory, "valid"),
                                     JsonObject{{"liquidEngineParameters", engine},
                                                {"backgroundDrain", 12}});
        if (!fixture.check(bool(valid), valid ? "load liquid engine fields" : valid.error().what()))
            return;
        auto parameters = (*valid)->liquid_engine_parameters();
        fixture.check(parameters.lateralMoveFactor == 1, "read lateralMoveFactor");
        fixture.check(parameters.spreadOverfillUpFactor == 2, "read spreadOverfillUpFactor");
        fixture.check(parameters.spreadOverfillLateralFactor == 3,
                      "read spreadOverfillLateralFactor");
        fixture.check(parameters.spreadOverfillDownFactor == 4, "read spreadOverfillDownFactor");
        fixture.check(parameters.pressureEqualizeFactor == 5, "read pressureEqualizeFactor");
        fixture.check(parameters.pressureMoveFactor == 6, "read pressureMoveFactor");
        fixture.check(parameters.maximumPressureLevelImbalance == 7,
                      "read maximumPressureLevelImbalance");
        fixture.check(parameters.minimumLivenPressureChange == 8,
                      "read minimumLivenPressureChange");
        fixture.check(parameters.minimumLivenLevelChange == 9, "read minimumLivenLevelChange");
        fixture.check(parameters.minimumLiquidLevel == 10, "read minimumLiquidLevel");
        fixture.check(parameters.interactTransformationLevel == 11,
                      "read interactTransformationLevel");
        fixture.check((*valid)->background_drain() == 12, "read backgroundDrain");

        constexpr std::string_view FIELDS[] = {"lateralMoveFactor",
                                               "spreadOverfillUpFactor",
                                               "spreadOverfillLateralFactor",
                                               "spreadOverfillDownFactor",
                                               "pressureEqualizeFactor",
                                               "pressureMoveFactor",
                                               "maximumPressureLevelImbalance",
                                               "minimumLivenPressureChange",
                                               "minimumLivenLevelChange",
                                               "minimumLiquidLevel",
                                               "interactTransformationLevel"};
        unsigned index = 0;
        for (auto name : FIELDS) {
            auto field = std::string(name);
            for (bool missing : {true, false}) {
                auto changed = missing ? engine.erase(name) : engine.set(name, "not a float");
                if (!fixture.check(bool(changed), field))
                    return;
                auto loaded =
                    liquids_fixture(fixture,
                                    File::relative_to(*directory, Star::format("case{}", index++)),
                                    JsonObject{{"liquidEngineParameters", *changed},
                                               {"backgroundDrain", 12}});
                fixture.check(!loaded && loaded.error().is<JsonException>(),
                              (missing ? "missing " : "wrong type for ") + field);
            }
        }

        for (bool missing : {true, false}) {
            Json config = missing ? Json(JsonObject{{"liquidEngineParameters", engine}})
                                  : Json(JsonObject{{"liquidEngineParameters", engine},
                                                    {"backgroundDrain", false}});
            auto outer =
                liquids_fixture(fixture,
                                File::relative_to(*directory, missing ? String("outerMissing")
                                                                      : String("outerType")),
                                config);
            fixture.check(!outer && outer.error().is<JsonException>(),
                          missing ? "missing backgroundDrain" : "wrong type for backgroundDrain");
        }
    });

JsonObject liquid_asset(std::int64_t id, String name, std::int64_t tickDelta = 1,
                        JsonArray interactions = {}) {
    return JsonObject{{"liquidId", id},
                      {"name", std::move(name)},
                      {"tickDelta", tickDelta},
                      {"color", JsonArray{0, 0, 0, 255}},
                      {"interactions", std::move(interactions)}};
}

const GameTestRegistration LIQUID_CONFLICT_PROVIDERS(
    "LiquidsDatabaseTest", "SummaryIdentifiesBothDeclarationProviders", [](GameTest& fixture) {
        auto& root = fixture.root();
        TestDirectory directory(root.random());
        ASSERT_TRUE(directory);
        auto a = File::relative_to(*directory, "one");
        auto b = File::relative_to(*directory, "two");
        ASSERT_TRUE(File::create_directories(a));
        ASSERT_TRUE(File::create_directories(b));
        ASSERT_TRUE(File::write_file(String(R"({"name":"mod_a","friendlyName":"Amber"})"),
                                     File::relative_to(a, "_metadata")));
        ASSERT_TRUE(File::write_file(String(R"({"name":"mod_b","friendlyName":"Coral"})"),
                                     File::relative_to(b, "_metadata")));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(a, "preload.config")));
        Json config =
            JsonObject{{"liquidEngineParameters", liquid_engine_config()}, {"backgroundDrain", 0}};
        ASSERT_TRUE(
            File::write_file(config.print_json().value(), File::relative_to(a, "liquids.config")));
        ASSERT_TRUE(File::write_file(Json(liquid_asset(12, "amber")).print_json().value(),
                                     File::relative_to(a, "a.liquid")));
        ASSERT_TRUE(File::write_file(Json(liquid_asset(12, "coral")).print_json().value(),
                                     File::relative_to(b, "b.liquid")));

        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, root.random(), root.log_map(), settings, {a, b});
        ASSERT_TRUE(assets) << assets.error().what();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto catalog = LiquidsDatabase::create(**assets, **materials);
        ASSERT_FALSE(catalog);
        auto brief = exception_summary(catalog.error());
        EXPECT_TRUE(brief.contains("Duplicate liquidId 12")) << brief;
        EXPECT_TRUE(brief.contains("/a.liquid") && brief.contains("friendlyName 'Amber'")) << brief;
        EXPECT_TRUE(brief.contains("/b.liquid") && brief.contains("friendlyName 'Coral'")) << brief;
    });

const GameTestRegistration LIQUID_CATALOG_IDENTITY(
    "LiquidsDatabaseTest", "RejectsDuplicateAndReservedIdentities", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        Json config =
            JsonObject{{"liquidEngineParameters", liquid_engine_config()}, {"backgroundDrain", 0}};
        auto expectRejected = [&](String const& reason, Json first, Json second) {
            auto catalog =
                liquids_fixture(fixture, File::relative_to(*directory, reason), config,
                                {{"a.liquid", std::move(first)}, {"b.liquid", std::move(second)}});
            fixture.check(!catalog && catalog.error().is<LiquidException>(), reason.utf8());
        };
        expectRejected("duplicate-id", liquid_asset(1, "first"), liquid_asset(1, "second"));
        expectRejected("duplicate-name", liquid_asset(1, "first"), liquid_asset(2, "first"));
        expectRejected("duplicate-pair", liquid_asset(1, "first"), liquid_asset(1, "first"));
        expectRejected("reserved-id", liquid_asset(1, "first"), liquid_asset(0, "notempty"));
        expectRejected("reserved-name", liquid_asset(1, "first"), liquid_asset(2, "empty"));
    });

const GameTestRegistration LIQUID_CATALOG_WIDTHS(
    "LiquidsDatabaseTest", "RejectsOutOfRangeLiquidIdsAndTickDelta", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        Json config =
            JsonObject{{"liquidEngineParameters", liquid_engine_config()}, {"backgroundDrain", 0}};
        auto expectRejected = [&](String const& reason, Json liquid) {
            auto catalog = liquids_fixture(fixture, File::relative_to(*directory, reason), config,
                                           {{"test.liquid", std::move(liquid)}});
            fixture.check(!catalog && catalog.error().is<LiquidException>(), reason.utf8());
        };
        expectRejected("liquid-id-overflow", liquid_asset(256, "test"));
        expectRejected("interaction-target-overflow",
                       liquid_asset(1, "test", 1,
                                    {JsonObject{{"liquid", 256}, {"liquidResult", 1}}}));
        expectRejected("interaction-result-overflow",
                       liquid_asset(1, "test", 1,
                                    {JsonObject{{"liquid", 1}, {"liquidResult", 256}}}));
        expectRejected("negative-interaction-target",
                       liquid_asset(1, "test", 1,
                                    {JsonObject{{"liquid", -1}, {"liquidResult", 1}}}));
        expectRejected("negative-interaction-result",
                       liquid_asset(1, "test", 1,
                                    {JsonObject{{"liquid", 1}, {"liquidResult", -1}}}));
        constexpr auto OVERFLOW = std::int64_t{std::numeric_limits<unsigned>::max()} + 1;
        expectRejected("tick-delta-overflow", liquid_asset(1, "test", OVERFLOW));
    });

const GameTestRegistration LIQUID_CATALOG_LOOKUP(
    "LiquidsDatabaseTest", "SparseLookupPreservesInteractionsAndLazyDescriptions",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto materials = fixture.root().content().get<MaterialDatabase>();
        if (!fixture.check(bool(materials),
                           materials ? "load materials" : materials.error().what()))
            return;
        auto dirt = (*materials)->material_id("dirt");
        if (!fixture.check(bool(dirt), dirt ? "resolve dirt material" : dirt.error().what()))
            return;

        auto source = liquid_asset(17, "source", 0,
                                   {
                                       JsonObject{{"liquid", 255}, {"liquidResult", 2}},
                                       JsonObject{{"liquid", 91}, {"liquidResult", 2}},
                                       JsonObject{{"liquid", 91}, {"liquidResult", 255}},
                                       JsonObject{{"liquid", 2},
                                                  {"materialResult", "dirt"},
                                                  {"liquidResult", 255}},
                                       JsonObject{{"liquid", 92}, {"liquidResult", 93}},
                                       JsonObject{{"liquid", 0}, {"liquidResult", 0}},
                                   });
        source["description"] = "Default description";
        source["humanDescription"] = "Human description";
        source["avianDescription"] = false;
        Json config =
            JsonObject{{"liquidEngineParameters", liquid_engine_config()}, {"backgroundDrain", 0}};
        auto loaded =
            liquids_fixture(fixture, *directory, config,
                            {{"a-source.liquid", std::move(source)},
                             {"b-high.liquid",
                              liquid_asset(255, "high", 1,
                                           {JsonObject{{"liquid", 17}, {"liquidResult", 17}}})},
                             {"z-low.liquid", liquid_asset(2, "low")}});
        if (!fixture.check(bool(loaded), loaded ? "load sparse catalog" : loaded.error().what()))
            return;
        auto const& catalog = **loaded;

        auto settings = catalog.all_liquid_settings();
        static_assert(std::same_as<std::ranges::range_reference_t<decltype(settings)>,
                                   LiquidSettings const&>);
        std::vector<LiquidId> ids;
        for (auto const& entry : settings)
            ids.push_back(entry.id);
        fixture.check(ids == std::vector<LiquidId>{2, 17, 255},
                      "settings contain only registered IDs in ascending order");
        fixture.check(catalog.liquid_id("source") == LiquidId{17} &&
                          catalog.liquid_name(255) == String("high"),
                      "look up registered IDs and names");
        fixture.check(catalog.is_valid_liquid_id(EMPTY_LIQUID_ID) &&
                          catalog.is_liquid_name("empty") &&
                          catalog.liquid_id("empty") == EMPTY_LIQUID_ID &&
                          catalog.liquid_name(EMPTY_LIQUID_ID) == String("empty") &&
                          !catalog.liquid_settings(EMPTY_LIQUID_ID),
                      "empty is a reserved name and ID, not a catalog entry");
        fixture.check(!catalog.is_valid_liquid_id(91) && !catalog.liquid_settings(91),
                      "an unregistered interaction target does not fill a catalog hole");
        auto entry = catalog.liquid_settings(17);
        fixture.check(entry && entry->get().tickDelta == 0, "zero tickDelta disables scheduling");

        auto forward = catalog.interact(17, 255);
        auto backwards = catalog.interact(255, 17);
        // Mutual references guarantee a forward reference regardless of asset scan order.
        fixture.check(forward && forward->maybe_right() == LiquidId{2} && backwards &&
                          backwards->maybe_right() == LiquidId{17},
                      "resolve forward target and result IDs");
        auto repeated = catalog.interact(17, 91);
        fixture.check(repeated && repeated->maybe_right() == LiquidId{255},
                      "last interaction for a target wins");
        auto material = catalog.interact(17, 2);
        fixture.check(material && material->maybe_left() == *dirt,
                      "materialResult takes precedence over liquidResult");
        fixture.check(!catalog.interact(2, 17), "interactions do not install a reverse rule");
        auto unregistered = catalog.interact(17, 92);
        fixture.check(unregistered && unregistered->maybe_right() == LiquidId{93},
                      "in-range targets and results need not be registered");
        auto empty = catalog.interact(17, EMPTY_LIQUID_ID);
        fixture.check(empty && empty->maybe_right() == EMPTY_LIQUID_ID,
                      "interaction IDs may be zero");

        fixture.check(catalog.liquid_description(17, "human") == String("Human description"),
                      "use species description");
        fixture.check(catalog.liquid_description(17, "floran") == String("Default description") &&
                          catalog.liquid_description(17) == String("Default description"),
                      "fall back to generic description when species has no override");
        auto malformed = catalog.liquid_description(17, "avian");
        fixture.check(!malformed && malformed.error().is<JsonException>(),
                      "malformed species description fails only when requested");
        fixture.check(catalog.liquid_description(2, "avian") == String() &&
                          catalog.liquid_description(EMPTY_LIQUID_ID) == String(),
                      "missing descriptions and empty liquid yield empty text");
    });

template <int basinWidth, int basinHeight>
class SizedLiquidBasin : public CellularLiquidWorld<LiquidId> {
public:
    static constexpr int WIDTH = basinWidth;
    static constexpr int HEIGHT = basinHeight;
    std::array<CellularLiquidFlowCell<LiquidId>, WIDTH * HEIGHT> cells{};
    mutable bool failNextRead = false;

    Vec2I unique_location(Vec2I const& position) const override {
        return {(position[0] % WIDTH + WIDTH) % WIDTH, position[1]};
    }

    std::expected<CellularLiquidCell<LiquidId>, StarException>
    cell(Vec2I const& position) const override {
        if (std::exchange(failNextRead, false))
            return std::unexpected(StarException("Transient basin read failure"));
        auto point = unique_location(position);
        if (point[1] < 0 || point[1] >= HEIGHT)
            return CellularLiquidCollisionCell{};
        return cells[point[1] * WIDTH + point[0]];
    }

    std::expected<void, StarException>
    set_flow(Vec2I const& position, CellularLiquidFlowCell<LiquidId> const& flow) override {
        auto point = unique_location(position);
        if (point[1] < 0 || point[1] >= HEIGHT)
            return std::unexpected(
                StarException("Liquid flow attempted to overwrite basin boundary"));
        cells[point[1] * WIDTH + point[0]] = flow;
        return {};
    }

    float mass() const {
        float total = 0;
        for (auto const& cell : cells)
            total += cell.level;
        return total;
    }
};
using LiquidBasin = SizedLiquidBasin<5, 3>;

const GameTestRegistration
    LIQUID_BORROW_RECOVERY("LiquidEngine", "WrappedFlowConservesMassAfterReadFailure",
                           [](GameTest& fixture) {
                               auto database = fixture.root().content().get<LiquidsDatabase>();
                               ASSERT_TRUE(database) << database.error().what();
                               auto water = (*database)->liquid_id("water");
                               ASSERT_TRUE(water) << water.error().what();
                               auto parameters = (*database)->liquid_engine_parameters();
                               // A closed basin has no drain or sub-threshold evaporation.
                               parameters.minimumLiquidLevel = 0;
                               auto basin = std::make_shared<LiquidBasin>();
                               basin->cells[2 * LiquidBasin::WIDTH] = {*water, 2.0f, 0.0f};
                               LiquidCellEngine<LiquidId> engine(43, parameters, basin);
                               engine.visit_location({0, 2});
                               ASSERT_TRUE(engine.update());
                               basin->failNextRead = true;
                               auto failed = engine.update();
                               ASSERT_FALSE(failed);
                               EXPECT_FLOAT_EQ(basin->mass(), 2.0f);

                               engine.visit_location({0, 2});
                               for (unsigned tick = 0; tick < 64; ++tick) {
                                   auto updated = engine.update();
                                   ASSERT_TRUE(updated) << updated.error().what();
                                   EXPECT_NEAR(basin->mass(), 2.0f, 0.0001f);
                               }
                               float bottomMass = 0;
                               for (int x = 0; x < LiquidBasin::WIDTH; ++x)
                                   bottomMass += basin->cells[x].level;
                               EXPECT_GT(bottomMass, 0.5f);
                               EXPECT_GT(basin->cells[LiquidBasin::WIDTH - 1].level, 0.01f);
                           });

class CallbackLiquidBasin : public CellularLiquidWorld<LiquidId> {
public:
    LiquidId water;
    LiquidId lava;
    std::optional<char> failure;
    std::vector<char> calls;
    unsigned sourceWrites = 0;
    std::array<CellularLiquidFlowCell<LiquidId>, 2> flows;
    std::vector<Vec2I> committedWrites;
    std::function<void()> interaction;

    CallbackLiquidBasin(LiquidId water, LiquidId lava)
        : water(water),
          lava(lava),
          flows{{{water, 0.5f, 0}, {lava, 0.5f, 0}}} {}

    std::expected<CellularLiquidCell<LiquidId>, StarException> cell(Vec2I const& p) const override {
        if (p == Vec2I(0, 0))
            return CellularLiquidSourceCell<LiquidId>{water, 0};
        if (p[1] == 0 && p[0] >= 1 && p[0] <= 2)
            return flows[p[0] - 1];
        return CellularLiquidCollisionCell{};
    }

    std::expected<void, StarException> record(char kind) {
        calls.push_back(kind);
        if (failure == kind && (kind != 'w' || !committedWrites.empty()))
            return std::unexpected(
                LiquidCallbackFailure(Star::format("Injected liquid callback {}", kind)));
        return {};
    }

    std::expected<void, StarException>
    set_flow(Vec2I const& p, CellularLiquidFlowCell<LiquidId> const& flow) override {
        if (p == Vec2I(0, 0)) {
            ++sourceWrites;
            return std::unexpected(StarException("Source cell was written as flow"));
        }
        auto recorded = record('w');
        if (!recorded)
            return recorded;
        flows[p[0] - 1] = flow;
        committedWrites.push_back(p);
        return {};
    }

    std::expected<void, StarException> liquid_interaction(Vec2I const&, LiquidId, Vec2I const&,
                                                          LiquidId) override {
        auto recorded = record('i');
        if (recorded && interaction)
            interaction();
        return recorded;
    }

    std::expected<void, StarException> liquid_collision(Vec2I const&, LiquidId,
                                                        Vec2I const&) override {
        return record('c');
    }
};

const GameTestRegistration LIQUID_CALLBACK_RECOVERY(
    "LiquidEngine", "PhaseStorageSurvivesSourceAndCallbackFailures", [](GameTest& fixture) {
        auto database = fixture.root().content().get<LiquidsDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto water = (*database)->liquid_id("water");
        ASSERT_TRUE(water) << water.error().what();
        auto lava = (*database)->liquid_id("lava");
        ASSERT_TRUE(lava) << lava.error().what();
        for (char failure : {'w', 'i', 'c'}) {
            SCOPED_TRACE(failure);
            auto basin = std::make_shared<CallbackLiquidBasin>(*water, *lava);
            LiquidCellEngine<LiquidId> engine(43, {}, basin);
            engine.visit_region(RectI(0, 0, 3, 1));
            ASSERT_TRUE(engine.update());
            basin->failure = failure;
            auto failed = engine.update();
            ASSERT_FALSE(failed);
            EXPECT_TRUE(failed.error().is<LiquidCallbackFailure>());
            ASSERT_FALSE(basin->calls.empty());
            EXPECT_EQ(basin->calls.back(), failure);
            if (failure == 'w') {
                EXPECT_EQ(basin->calls.size(), 2u);
                EXPECT_EQ(basin->committedWrites.size(), 1u);
                EXPECT_FLOAT_EQ(basin->flows[basin->committedWrites.front()[0] - 1].level, 0.5f);
                auto committed = basin->committedWrites.front()[0] - 1;
                EXPECT_FLOAT_EQ(basin->flows[committed].pressure, 0.5f);
                EXPECT_FLOAT_EQ(basin->flows[1 - committed].pressure, 0.0f);
            } else {
                EXPECT_EQ(std::count(basin->calls.begin(), basin->calls.end(), failure), 1);
                EXPECT_EQ(std::count(basin->calls.begin(), basin->calls.end(), 'w'), 2);
                if (failure == 'i')
                    EXPECT_EQ(std::count(basin->calls.begin(), basin->calls.end(), 'c'), 0);
            }
            basin->failure.reset();
            // The previous contacts no longer exist. A fresh activation-only tick
            // must not replay a write-failed interaction or an undelivered collision.
            basin->flows[1].liquid = *water;
            basin->calls.clear();
            ASSERT_TRUE(engine.update());
            EXPECT_TRUE(basin->calls.empty());
            basin->flows[1].liquid = *lava;
            // Exercise repeated fresh activation/simulation phases after all three
            // early returns, with source-state neighbors borrowing arena-backed cells.
            for (unsigned tick = 0; tick < 128; ++tick) {
                basin->calls.clear();
                engine.visit_region(RectI(0, 0, 3, 1));
                ASSERT_TRUE(engine.update());
            }
            EXPECT_EQ(basin->sourceWrites, 0u);
        }
        auto basin = std::make_shared<CallbackLiquidBasin>(*water, *lava);
        LiquidCellEngine<LiquidId> engine(43, {}, basin);
        engine.visit_region(RectI(0, 0, 3, 1));
        ASSERT_TRUE(engine.update());
        basin->interaction = [&] {
            basin->flows[1].liquid = *water;
            engine.visit_location({2, 0});
        };
        ASSERT_TRUE(engine.update());
        // The pressure correction also revisits x=1 and its source neighbor x=0.
        EXPECT_EQ(engine.active_cells(*water), 3u);
        EXPECT_EQ(engine.active_cells(*lava), 0u);
        EXPECT_EQ(basin->sourceWrites, 0u);

        auto emitting = std::make_shared<CallbackLiquidBasin>(*water, *lava);
        LiquidCellEngineParameters sourceParameters{};
        sourceParameters.lateralMoveFactor = 0.5f;
        LiquidCellEngine<LiquidId> sourceEngine(43, sourceParameters, emitting);
        sourceEngine.visit_region(RectI(0, 0, 3, 1));
        ASSERT_TRUE(sourceEngine.update());
        ASSERT_TRUE(sourceEngine.update());
        EXPECT_FLOAT_EQ(emitting->flows[0].level, 0.75f);
        EXPECT_FLOAT_EQ(emitting->flows[1].level, 0.5f);
        EXPECT_EQ(emitting->sourceWrites, 0u);
    });

const GameTestRegistration LIQUID_BUDGET_ORDERING(
    "LiquidEngine", "UnlimitedCellsAfterBudgetAndOverlappingRegions", [](GameTest& fixture) {
        auto database = fixture.root().content().get<LiquidsDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto water = (*database)->liquid_id("water");
        ASSERT_TRUE(water) << water.error().what();
        auto lava = (*database)->liquid_id("lava");
        ASSERT_TRUE(lava) << lava.error().what();
        // Isolated cells have no flow or pressure changes, so processing a cell
        // retires it. Active selection is observable without solver instrumentation.
        LiquidCellEngineParameters parameters{};
        auto basin = std::make_shared<BudgetLiquidBasin>();
        LiquidCellEngine<LiquidId> engine(43, parameters, basin);
        engine.set_processing_limit(0);
        for (int i = 0; i < BudgetLiquidBasin::COUNT; ++i) {
            basin->cells[i] = {i % 2 ? *lava : *water, 0.5f, 0.5f};
            // Publish separately to establish a deterministic order in each liquid's
            // activation queue, independent of the visited-location hash set.
            engine.visit_location({i * 2, 0});
            ASSERT_TRUE(engine.update());
        }
        ASSERT_EQ(engine.active_cells(), basin->cells.size());
        engine.set_processing_limit(2);
        // Engine membership uses Rect::contains (inclusive max), not belongs.
        // End at odd x=29 so x=28 is unlimited but x=30 remains ordinary.
        engine.set_no_processing_limit_regions({RectI(20, 0, 28, 1), RectI(24, 0, 29, 1)});
        basin->failNextRead = true;
        auto failed = engine.update();
        ASSERT_FALSE(failed);
        ASSERT_EQ(engine.active_cells(), basin->cells.size());
        ASSERT_TRUE(engine.update());
        for (int i = 0; i < BudgetLiquidBasin::COUNT; ++i) {
            bool unlimited = i >= 10 && i <= 14;
            EXPECT_EQ(engine.is_active({i * 2, 0}), !(i < 4 || unlimited)) << i;
            EXPECT_FLOAT_EQ(basin->cells[i].level, 0.5f);
            EXPECT_FLOAT_EQ(basin->cells[i].pressure, 0.5f);
            EXPECT_EQ(basin->cells[i].liquid, i % 2 ? *lava : *water);
        }
        EXPECT_EQ(engine.active_cells(), 7u);

        // Keep the same windows while retired cells become active again. The newly
        // unlimited cell must run with a zero ordinary budget; the newly ordinary
        // cell must stay behind the previously queued ordinary cells.
        engine.set_processing_limit(0);
        engine.visit_location({24, 0});
        engine.visit_location({0, 0});
        ASSERT_TRUE(engine.update());
        EXPECT_TRUE(engine.is_active({24, 0}));
        EXPECT_TRUE(engine.is_active({0, 0}));
        EXPECT_EQ(engine.active_cells(), 9u);
        basin->failNextRead = true;
        ASSERT_FALSE(engine.update());
        EXPECT_EQ(engine.active_cells(), 9u);
        ASSERT_TRUE(engine.update());
        EXPECT_FALSE(engine.is_active({24, 0}));
        EXPECT_TRUE(engine.is_active({0, 0}));
        EXPECT_EQ(engine.active_cells(), 8u);
        engine.set_processing_limit(1);
        ASSERT_TRUE(engine.update());
        EXPECT_FALSE(engine.is_active({8, 0}));
        EXPECT_FALSE(engine.is_active({10, 0}));
        EXPECT_TRUE(engine.is_active({0, 0}));
        EXPECT_EQ(engine.active_cells(), 6u);

        // Replacing the monitored windows must expose former unlimited cells to the
        // ordinary budget and include newly monitored cells without stale indexing.
        engine.set_processing_limit(0);
        engine.set_no_processing_limit_regions({RectI(30, 0, 32, 1)});
        ASSERT_TRUE(engine.update());
        EXPECT_FALSE(engine.is_active({30, 0}));
        EXPECT_TRUE(engine.is_active({12, 0}));
        EXPECT_TRUE(engine.is_active({18, 0}));
        EXPECT_EQ(engine.active_cells(), 5u);
        engine.set_processing_limit({});
        engine.set_liquid_tick_delta(*lava, 0);
        ASSERT_TRUE(engine.update());
        EXPECT_EQ(engine.active_cells(*water), 0u);
        EXPECT_EQ(engine.active_cells(*lava), 2u);
        engine.set_processing_limit(0);
        engine.set_no_processing_limit_regions({RectI(18, 0, 18, 1)});
        engine.set_liquid_tick_delta(*lava, 1);
        ASSERT_TRUE(engine.update());
        EXPECT_FALSE(engine.is_active({18, 0}));
        EXPECT_EQ(engine.active_cells(*lava), 1u);
        engine.set_processing_limit({});
        ASSERT_TRUE(engine.update());
        EXPECT_EQ(engine.active_cells(), 0u);
    });

const GameTestRegistration LIQUID_PARTIAL_READ_RECOVERY(
    "LiquidEngine", "LateReadFailurePreservesRetirementAndBudgetOrder", [](GameTest& fixture) {
        auto database = fixture.root().content().get<LiquidsDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto water = (*database)->liquid_id("water");
        ASSERT_TRUE(water) << water.error().what();
        // Fail inside the ordinary prefix, then at two different positions in the
        // unlimited suffix after the ordinary budget has already been exhausted.
        for (unsigned successfulReads : {1u, 3u, 5u}) {
            SCOPED_TRACE(successfulReads);
            LiquidCellEngineParameters parameters{};
            auto basin = std::make_shared<BudgetLiquidBasin>();
            LiquidCellEngine<LiquidId> engine(43, parameters, basin);
            engine.set_processing_limit(0);
            for (int i = 0; i < BudgetLiquidBasin::COUNT; ++i) {
                basin->cells[i] = {*water, 0.5f, 0.5f};
                engine.visit_location({i * 2, 0});
                ASSERT_TRUE(engine.update());
            }
            engine.set_processing_limit(2);
            engine.set_no_processing_limit_regions({RectI(20, 0, 28, 1), RectI(24, 0, 29, 1)});
            basin->readsBeforeFailure = successfulReads;
            auto failed = engine.update();
            ASSERT_FALSE(failed);
            // The environment fails during selected-cell reads, before finalization.
            // Successful selections have already retired; the failed cell and all
            // later selections must remain active for recovery.
            constexpr std::array<int, 7> SELECTED = {0, 1, 10, 11, 12, 13, 14};
            for (int i = 0; i < BudgetLiquidBasin::COUNT; ++i) {
                bool retired = std::find(SELECTED.begin(), SELECTED.begin() + successfulReads, i) !=
                               SELECTED.begin() + successfulReads;
                EXPECT_EQ(engine.is_active({i * 2, 0}), !retired) << i;
            }
            auto expectConservedBasin = [&] {
                float mass = 0;
                for (auto const& cell : basin->cells) {
                    EXPECT_EQ(cell.liquid, *water);
                    EXPECT_FLOAT_EQ(cell.level, 0.5f);
                    EXPECT_FLOAT_EQ(cell.pressure, 0.5f);
                    mass += cell.level;
                }
                EXPECT_FLOAT_EQ(mass, BudgetLiquidBasin::COUNT * 0.5f);
            };
            expectConservedBasin();

            auto recovered = engine.update();
            ASSERT_TRUE(recovered) << recovered.error().what();
            // Recovery gets a fresh budget, not a replay of the failed tick. One
            // ordinary cell retired before the first fault, two before the others.
            int ordinaryRetired = successfulReads == 1 ? 3 : 4;
            for (int i = 0; i < BudgetLiquidBasin::COUNT; ++i) {
                bool retired = i < ordinaryRetired || (i >= 10 && i <= 14);
                EXPECT_EQ(engine.is_active({i * 2, 0}), !retired) << i;
            }
            expectConservedBasin();

            engine.set_processing_limit(0);
            ASSERT_TRUE(engine.update());
            EXPECT_TRUE(engine.is_active({ordinaryRetired * 2, 0}));
            engine.set_processing_limit(1);
            ASSERT_TRUE(engine.update());
            EXPECT_FALSE(engine.is_active({ordinaryRetired * 2, 0}));
            EXPECT_TRUE(engine.is_active({(ordinaryRetired + 1) * 2, 0}));
            expectConservedBasin();
        }
    });
const GameTestRegistration LIQUID_CACHE_MOVES(
    "LiquidEngine", "WorkingCacheSurvivesMovesAndRepeatedPhaseFailures", [](GameTest& fixture) {
        auto database = fixture.root().content().get<LiquidsDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto water = (*database)->liquid_id("water");
        ASSERT_TRUE(water) << water.error().what();
        auto parameters = (*database)->liquid_engine_parameters();
        parameters.minimumLiquidLevel = 0;
        auto basin = std::make_shared<LiquidBasin>();
        basin->cells[0] = {*water, 2.0f, 0.0f};
        LiquidCellEngine<LiquidId> original(43, parameters, basin);
        original.visit_region(RectI(0, 0, LiquidBasin::WIDTH, LiquidBasin::HEIGHT));
        ASSERT_TRUE(original.update());
        auto moved = std::move(original);
        LiquidCellEngine<LiquidId> engine(44, parameters, basin);
        engine.visit_location({0, 0});
        ASSERT_TRUE(engine.update());
        engine = std::move(moved);
        for (unsigned tick = 0; tick < 4096; ++tick) {
            if (tick % 31 == 0) {
                engine.visit_location({0, 0});
                basin->failNextRead = true;
                EXPECT_FALSE(engine.update());
                // A second consecutive failure must discard the first phase too.
                basin->failNextRead = true;
                EXPECT_FALSE(engine.update());
            }
            engine.visit_region(RectI(0, 0, LiquidBasin::WIDTH, LiquidBasin::HEIGHT));
            auto updated = engine.update();
            ASSERT_TRUE(updated) << updated.error().what();
            EXPECT_NEAR(basin->mass(), 2.0f, 0.0001f);
        }
    });

const GameTestRegistration LIQUID_READBACK_SCALES(
    "LiquidEngine", "ReadbackScaleChangesRecoverFromLateReadFailure", [](GameTest& fixture) {
        auto database = fixture.root().content().get<LiquidsDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto water = (*database)->liquid_id("water");
        ASSERT_TRUE(water) << water.error().what();
        struct Basin : SizedLiquidBasin<8194, 1> {
            mutable std::optional<unsigned> readsBeforeFailure;
            mutable std::uint64_t trace = 1469598103934665603ULL;
            void mix(std::uint32_t value) const {
                trace = (trace ^ value) * 1099511628211ULL;
            }
            std::expected<CellularLiquidCell<LiquidId>, StarException>
            cell(Vec2I const& p) const override {
                mix(p[0]);
                mix(p[1]);
                if (readsBeforeFailure) {
                    if (*readsBeforeFailure == 0) {
                        readsBeforeFailure.reset();
                        return std::unexpected(
                            LiquidReadbackFailure("Late scalable readback failure"));
                    }
                    --*readsBeforeFailure;
                }
                return SizedLiquidBasin<8194, 1>::cell(p);
            }
            std::expected<void, StarException>
            set_flow(Vec2I const& p, CellularLiquidFlowCell<LiquidId> const& flow) override {
                mix(p[0]);
                mix(p[1]);
                mix(std::bit_cast<std::uint32_t>(flow.level));
                mix(std::bit_cast<std::uint32_t>(flow.pressure));
                return SizedLiquidBasin<8194, 1>::set_flow(p, flow);
            }
        };
        auto basin = std::make_shared<Basin>();
        for (auto& cell : basin->cells)
            cell = {*water, 0.5f, 0.5f};
        LiquidCellEngine<LiquidId> engine(43, {}, basin);
        for (unsigned visits : {512u, 2048u, 8192u, 2048u}) {
            SCOPED_TRACE(visits);
            engine.set_processing_limit(0);
            engine.visit_region(RectI(0, 0, visits, 1));
            if (visits >= 2048) {
                basin->readsBeforeFailure = 20;
                auto failed = engine.update();
                ASSERT_FALSE(failed);
                EXPECT_TRUE(failed.error().is<LiquidReadbackFailure>());
                engine.visit_region(RectI(0, 0, visits, 1));
            }
            ASSERT_TRUE(engine.update());
            EXPECT_EQ(engine.active_cells(), visits + 2);
            engine.set_processing_limit({});
            ASSERT_TRUE(engine.update());
            EXPECT_EQ(engine.active_cells(), 0u);
            for (auto const& cell : basin->cells) {
                EXPECT_EQ(cell.liquid, *water);
                EXPECT_FLOAT_EQ(cell.level, 0.5f);
                EXPECT_FLOAT_EQ(cell.pressure, 0.5f);
            }
        }
        testing::Test::RecordProperty("read_write_trace", std::to_string(basin->trace));
    });

class ParityLiquidBasin final : public CellularLiquidWorld<LiquidId> {
public:
    struct Write {
        Vec2I position;
        std::optional<LiquidId> liquid;
        // Ordered writes must preserve signed zero and NaN payloads, just
        // like the final cells. Floating-point equality cannot check either.
        std::uint32_t levelBits;
        std::uint32_t pressureBits;
        bool operator==(Write const&) const = default;
    };
    struct Interaction {
        Vec2I a;
        LiquidId aLiquid;
        Vec2I b;
        LiquidId bLiquid;
        bool operator==(Interaction const&) const = default;
    };
    struct Collision {
        Vec2I position;
        LiquidId liquid;
        Vec2I block;
        bool operator==(Collision const&) const = default;
    };

    ParityLiquidBasin(int width, int height)
        : width(width),
          height(height),
          cells(static_cast<std::size_t>(width * height)) {
        for (auto& cell : cells)
            cell = CellularLiquidFlowCell<LiquidId>{};
    }

    Vec2I unique_location(Vec2I const& position) const override {
        return {(position[0] % width + width) % width, position[1]};
    }

    std::expected<CellularLiquidCell<LiquidId>, StarException>
    cell(Vec2I const& position) const override {
        if (readsBeforeFailure) {
            if (*readsBeforeFailure == 0) {
                readsBeforeFailure.reset();
                return std::unexpected(StarException("Parity basin read failure"));
            }
            --*readsBeforeFailure;
        }
        ++reads;
        auto point = unique_location(position);
        if (point[1] < 0 || point[1] >= height)
            return CellularLiquidCollisionCell{};
        return cells[static_cast<std::size_t>(point[1] * width + point[0])];
    }

    std::expected<void, StarException>
    set_flow(Vec2I const& position, CellularLiquidFlowCell<LiquidId> const& flow) override {
        auto point = unique_location(position);
        if (point[1] < 0 || point[1] >= height)
            return std::unexpected(StarException("Parity basin flow outside bounds"));
        auto& target = cells[static_cast<std::size_t>(point[1] * width + point[0])];
        if (!std::holds_alternative<CellularLiquidFlowCell<LiquidId>>(target)) {
            ++invalidWrites;
            return std::unexpected(StarException("Parity basin wrote a non-flow cell"));
        }
        writes.push_back(Write{point, flow.liquid, std::bit_cast<std::uint32_t>(flow.level),
                               std::bit_cast<std::uint32_t>(flow.pressure)});
        target = flow;
        return {};
    }

    std::expected<void, StarException> liquid_interaction(Vec2I const& a, LiquidId aLiquid,
                                                          Vec2I const& b,
                                                          LiquidId bLiquid) override {
        interactions.push_back(Interaction{a, aLiquid, b, bLiquid});
        return {};
    }

    std::expected<void, StarException> liquid_collision(Vec2I const& position, LiquidId liquid,
                                                        Vec2I const& block) override {
        collisions.push_back(Collision{position, liquid, block});
        return {};
    }

    int width;
    int height;
    std::vector<CellularLiquidCell<LiquidId>> cells;
    mutable std::optional<unsigned> readsBeforeFailure;
    mutable std::size_t reads = 0;
    std::vector<Write> writes;
    std::vector<Interaction> interactions;
    std::vector<Collision> collisions;
    unsigned invalidWrites = 0;
};

void expect_liquid_parity(LiquidCellEngine<LiquidId> const& serialEngine,
                          LiquidCellEngine<LiquidId> const& parallelEngine,
                          ParityLiquidBasin const& serialBasin,
                          ParityLiquidBasin const& parallelBasin, LiquidId water, LiquidId lava) {
    EXPECT_EQ(serialEngine.active_cells(), parallelEngine.active_cells());
    EXPECT_EQ(serialEngine.active_cells(water), parallelEngine.active_cells(water));
    EXPECT_EQ(serialEngine.active_cells(lava), parallelEngine.active_cells(lava));
    EXPECT_EQ(serialBasin.reads, parallelBasin.reads);
    EXPECT_EQ(serialBasin.invalidWrites, 0u);
    EXPECT_EQ(parallelBasin.invalidWrites, 0u);
    EXPECT_TRUE(serialBasin.writes == parallelBasin.writes);
    EXPECT_TRUE(serialBasin.interactions == parallelBasin.interactions);
    EXPECT_TRUE(serialBasin.collisions == parallelBasin.collisions);
    EXPECT_EQ(serialBasin.cells.size(), parallelBasin.cells.size());
    for (std::size_t i = 0; i < serialBasin.cells.size() && i < parallelBasin.cells.size(); ++i) {
        auto const& left = serialBasin.cells[i];
        auto const& right = parallelBasin.cells[i];
        auto const leftIndex = left.index();
        EXPECT_EQ(leftIndex, right.index()) << i;
        if (leftIndex != right.index())
            continue;
        if (std::holds_alternative<CellularLiquidFlowCell<LiquidId>>(left)) {
            auto const& a = std::get<CellularLiquidFlowCell<LiquidId>>(left);
            auto const& b = std::get<CellularLiquidFlowCell<LiquidId>>(right);
            EXPECT_EQ(a.liquid, b.liquid) << i;
            EXPECT_EQ(std::bit_cast<std::uint32_t>(a.level), std::bit_cast<std::uint32_t>(b.level))
                << i;
            EXPECT_EQ(std::bit_cast<std::uint32_t>(a.pressure),
                      std::bit_cast<std::uint32_t>(b.pressure))
                << i;
        } else if (std::holds_alternative<CellularLiquidSourceCell<LiquidId>>(left)) {
            auto const& a = std::get<CellularLiquidSourceCell<LiquidId>>(left);
            auto const& b = std::get<CellularLiquidSourceCell<LiquidId>>(right);
            EXPECT_EQ(a.liquid, b.liquid) << i;
            EXPECT_EQ(std::bit_cast<std::uint32_t>(a.pressure),
                      std::bit_cast<std::uint32_t>(b.pressure))
                << i;
        }
    }
}

const GameTestRegistration LIQUID_PARALLEL_PARITY(
    "LiquidEngine", "ParallelPressureBatchesMatchSerial", [](GameTest& fixture) {
        auto database = fixture.root().content().get<LiquidsDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto water = (*database)->liquid_id("water");
        ASSERT_TRUE(water) << water.error().what();
        auto lava = (*database)->liquid_id("lava");
        ASSERT_TRUE(lava) << lava.error().what();
        auto parameters = (*database)->liquid_engine_parameters();
        parameters.minimumLiquidLevel = 0;
        constexpr std::uint64_t SEED = 43;

        // Exercise ordered writes after both sparse and dense activation.
        for (int height : {24, 64}) {
            SCOPED_TRACE(height);
            constexpr int WIDTH = 64;
            auto makeBasin = [&] {
                auto basin = std::make_shared<ParityLiquidBasin>(WIDTH, height);
                for (int y = 0; y < height; ++y) {
                    for (int x = 0; x < WIDTH; ++x) {
                        auto index = static_cast<std::size_t>(y * WIDTH + x);
                        if (y == 0) {
                            if (x == 8)
                                basin->cells[index] =
                                    CellularLiquidSourceCell<LiquidId>{*water, 1.0f};
                            else if (x == WIDTH - 8)
                                basin->cells[index] =
                                    CellularLiquidSourceCell<LiquidId>{*lava, 1.0f};
                            else
                                basin->cells[index] = CellularLiquidCollisionCell{};
                            continue;
                        }
                        if ((x * 7 + y * 11) % 31 == 0)
                            continue;
                        auto liquid = x < WIDTH / 2 ? *water : *lava;
                        float level = 0.35f + static_cast<float>((x * 13 + y * 7) % 13) * 0.09f;
                        float pressure = 0.1f + static_cast<float>((x * 5 + y * 3) % 9) * 0.17f;
                        basin->cells[index] =
                            CellularLiquidFlowCell<LiquidId>{liquid, level, pressure};
                    }
                }
                return basin;
            };
            ExecutionRuntime runtime("liquid parity", 2);
            SimulationBatches batches(runtime);
            auto serialBasin = makeBasin();
            auto parallelBasin = makeBasin();
            LiquidCellEngine<LiquidId> serialEngine(SEED, parameters, serialBasin);
            LiquidCellEngine<LiquidId> parallelEngine(SEED, parameters, parallelBasin, batches,
                                                      128);
            serialEngine.set_liquid_tick_delta(*lava, 2);
            parallelEngine.set_liquid_tick_delta(*lava, 2);
            auto region = RectI(0, 1, WIDTH, height);
            for (unsigned tick = 0; tick < 8; ++tick) {
                SCOPED_TRACE(tick);
                serialEngine.visit_region(region);
                parallelEngine.visit_region(region);
                auto serialUpdated = serialEngine.update();
                ASSERT_TRUE(serialUpdated) << serialUpdated.error().what();
                auto parallelUpdated = parallelEngine.update();
                ASSERT_TRUE(parallelUpdated) << parallelUpdated.error().what();
                EXPECT_GT(serialEngine.active_cells(), 512u);
                expect_liquid_parity(serialEngine, parallelEngine, *serialBasin, *parallelBasin,
                                     *water, *lava);
            }
        }

        {
            SCOPED_TRACE("lazy read failure");
            constexpr int WIDTH = 300;
            constexpr int HEIGHT = 2;
            ExecutionRuntime runtime("liquid failure parity", 2);
            SimulationBatches batches(runtime);
            auto makeBasin = [&] {
                auto basin = std::make_shared<ParityLiquidBasin>(WIDTH, HEIGHT);
                for (int x = 0; x < WIDTH; ++x) {
                    basin->cells[static_cast<std::size_t>(x)] =
                        CellularLiquidFlowCell<LiquidId>{*water, 1.0f, 0.5f};
                    basin->cells[static_cast<std::size_t>(WIDTH + x)] =
                        CellularLiquidCollisionCell{};
                }
                return basin;
            };
            auto serialBasin = makeBasin();
            auto parallelBasin = makeBasin();
            LiquidCellEngine<LiquidId> serialEngine(SEED, parameters, serialBasin);
            LiquidCellEngine<LiquidId> parallelEngine(SEED, parameters, parallelBasin, batches,
                                                      128);
            auto region = RectI(0, 0, WIDTH, 1);
            serialEngine.visit_region(region);
            parallelEngine.visit_region(region);
            ASSERT_TRUE(serialEngine.update());
            ASSERT_TRUE(parallelEngine.update());
            ASSERT_EQ(serialEngine.active_cells(), static_cast<std::size_t>(WIDTH));
            ASSERT_EQ(parallelEngine.active_cells(), static_cast<std::size_t>(WIDTH));
            for (int x = 0; x < WIDTH; ++x) {
                serialBasin->cells[static_cast<std::size_t>(WIDTH + x)] =
                    CellularLiquidFlowCell<LiquidId>{*water, 0.75f, 2.0f};
                parallelBasin->cells[static_cast<std::size_t>(WIDTH + x)] =
                    CellularLiquidFlowCell<LiquidId>{*water, 0.75f, 2.0f};
            }
            constexpr unsigned APPLIED_BEFORE_FAILURE = 271;
            serialBasin->readsBeforeFailure = static_cast<unsigned>(WIDTH) + APPLIED_BEFORE_FAILURE;
            parallelBasin->readsBeforeFailure =
                static_cast<unsigned>(WIDTH) + APPLIED_BEFORE_FAILURE;
            auto serialFailed = serialEngine.update();
            ASSERT_FALSE(serialFailed);
            auto parallelFailed = parallelEngine.update();
            ASSERT_FALSE(parallelFailed);
            EXPECT_EQ(serialFailed.error().what(), parallelFailed.error().what());
            expect_liquid_parity(serialEngine, parallelEngine, *serialBasin, *parallelBasin, *water,
                                 *lava);
            // Only working cells have changed. No flows publish until finish_physics_.
            EXPECT_TRUE(serialBasin->writes.empty());
            EXPECT_TRUE(parallelBasin->writes.empty());
            EXPECT_EQ(serialBasin->readsBeforeFailure, std::nullopt);
            EXPECT_EQ(parallelBasin->readsBeforeFailure, std::nullopt);
            for (unsigned tick = 0; tick < 3; ++tick) {
                SCOPED_TRACE(tick);
                serialEngine.visit_region(region);
                parallelEngine.visit_region(region);
                auto serialRecovered = serialEngine.update();
                ASSERT_TRUE(serialRecovered) << serialRecovered.error().what();
                auto parallelRecovered = parallelEngine.update();
                ASSERT_TRUE(parallelRecovered) << parallelRecovered.error().what();
                EXPECT_GT(serialEngine.active_cells(), 256u);
                expect_liquid_parity(serialEngine, parallelEngine, *serialBasin, *parallelBasin,
                                     *water, *lava);
            }
        }
    });

const GameTestRegistration LIQUID_PARALLEL_ORDERED_PRESSURE(
    "LiquidEngine", "PressureBatchesPreserveOrderedSpecialValues", [](GameTest& fixture) {
        auto database = fixture.root().content().get<LiquidsDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto water = (*database)->liquid_id("water");
        ASSERT_TRUE(water) << water.error().what();
        auto lava = (*database)->liquid_id("lava");
        ASSERT_TRUE(lava) << lava.error().what();
        auto parameters = (*database)->liquid_engine_parameters();
        parameters.minimumLiquidLevel = 0;
        constexpr std::uint64_t SEED = 43;
        constexpr int WIDTH = 624;  // 312 isolated cells > two full batch grains.
        constexpr float NAN_A = std::bit_cast<float>(0x7fc01234u);
        constexpr float NAN_B = std::bit_cast<float>(0x7fc05678u);
        constexpr float INFINITY = std::numeric_limits<float>::infinity();
        struct Case {
            float pressure;
            float level;
            float expectedPressure;
        };
        // Each cell has collisions above, below and on both sides, so the
        // limit phase computes ordered_max(pressure, ordered_min(level, 1)).
        std::array cases{
            Case{NAN_A, 0.5f, NAN_A},
            // A NaN level can clear the liquid at publication. Exercise NaN
            // payloads on pressure, which survives the entire tick.
            Case{NAN_B, 1.25f, NAN_B},
            Case{0.25f, 0.125f, 0.25f},
            Case{0.75f, 1.5f, 1.0f},
            Case{-2.0f, 0.5f, 0.5f},
            Case{2.0f, 0.25f, 2.0f},
            Case{INFINITY, 0.75f, INFINITY},
            Case{-INFINITY, 0.5f, 0.5f},
            Case{0.5f, INFINITY, 1.0f},
            Case{0.5f, 1.0f, 1.0f},
        };
        auto makeBasin = [&] {
            auto basin = std::make_shared<ParityLiquidBasin>(WIDTH, 1);
            for (int x = 0; x < WIDTH; x += 2) {
                auto const& value = cases[static_cast<std::size_t>(x / 2) % cases.size()];
                basin->cells[static_cast<std::size_t>(x)] =
                    CellularLiquidFlowCell<LiquidId>{*water, value.level, value.pressure};
                basin->cells[static_cast<std::size_t>(x + 1)] = CellularLiquidCollisionCell{};
            }
            return basin;
        };

        ExecutionRuntime runtime("ordered liquid pressure", 2);
        SimulationBatches batches(runtime);
        auto serialBasin = makeBasin();
        auto parallelBasin = makeBasin();
        LiquidCellEngine<LiquidId> serialEngine(SEED, parameters, serialBasin);
        LiquidCellEngine<LiquidId> parallelEngine(SEED, parameters, parallelBasin, batches, 128);
        auto const region = RectI(0, 0, WIDTH, 1);
        serialEngine.visit_region(region);
        parallelEngine.visit_region(region);
        ASSERT_TRUE(serialEngine.update());
        ASSERT_TRUE(parallelEngine.update());
        ASSERT_EQ(serialEngine.active_cells(), static_cast<std::size_t>(WIDTH / 2));
        ASSERT_EQ(parallelEngine.active_cells(), static_cast<std::size_t>(WIDTH / 2));
        ASSERT_TRUE(serialEngine.update());
        ASSERT_TRUE(parallelEngine.update());

        for (int x = 0; x < WIDTH; x += 2) {
            auto const& serialCell = std::get<CellularLiquidFlowCell<LiquidId>>(
                serialBasin->cells[static_cast<std::size_t>(x)]);
            auto const& parallelCell = std::get<CellularLiquidFlowCell<LiquidId>>(
                parallelBasin->cells[static_cast<std::size_t>(x)]);
            auto const& value = cases[static_cast<std::size_t>(x / 2) % cases.size()];
            EXPECT_EQ(serialCell.liquid, *water) << x;
            EXPECT_EQ(std::bit_cast<std::uint32_t>(serialCell.pressure),
                      std::bit_cast<std::uint32_t>(value.expectedPressure))
                << x;
            EXPECT_EQ(std::bit_cast<std::uint32_t>(parallelCell.pressure),
                      std::bit_cast<std::uint32_t>(value.expectedPressure))
                << x;
        }
        expect_liquid_parity(serialEngine, parallelEngine, *serialBasin, *parallelBasin, *water,
                             *lava);
    });
}  // namespace
