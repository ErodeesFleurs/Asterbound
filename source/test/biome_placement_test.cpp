#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.bi_map;
import star.biome;
import star.biome_placement;
import star.buffer;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.image;
import star.json;
import star.list;
import star.map;
import star.material_database;
import star.material_types;
import star.object_database;
import star.plant;
import star.random;
import star.rect;
import star.root;
import star.string;
import star.unicode;
import star.vector;
import star.world;
import star.world_generation;
import star.world_layout;
import star.world_parameters;
import star.world_server;
import star.world_template;
import star.world_tiles;

using namespace Star;

namespace {

Json distribution_config(String mode, String type, String const& objectName) {
    return JsonObject{{"mode", std::move(mode)},
                      {"type", "object"},
                      {"variants", 3},
                      {"priority", 0.375},
                      {"objectSets",
                       JsonArray{JsonObject{{"parameters", JsonObject{{"direction", "left"}}},
                                            {"pool", JsonArray{JsonArray{1.0, objectName}}}}}},
                      {"distribution", JsonObject{{"type", std::move(type)},
                                                  {"blockProbability", 0.75},
                                                  {"modulus", 5},
                                                  {"modulusVariance", 0.5},
                                                  {"densityOffset", 2.0}}}};
}

const GameTestRegistration STORAGE_ROUND_TRIP(
    "BiomePlacement", "ConfigAndStoragePreserveModesSeedsAndPlacement", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto database = fixture.root().object_database();
        ASSERT_TRUE(database) << database.error().what();
        auto names = (*database)->all_objects();
        ASSERT_FALSE(names.empty());
        constexpr std::uint64_t SEED = 0xfedcba9876543210ULL;
        std::array<std::pair<std::string_view, BiomePlacementMode>, 4> modes{
            {{"FlOoR", BiomePlacementMode::Floor},
             {"CeIlInG", BiomePlacementMode::Ceiling},
             {"BaCkGrOuNd", BiomePlacementMode::Background},
             {"OcEaN", BiomePlacementMode::Ocean}}};
        for (auto const& [mode, expectedMode] : modes) {
            for (std::string_view type : {"RaNdOm", "PeRiOdIc"}) {
                SCOPED_TRACE(mode);
                SCOPED_TRACE(type);
                auto config = distribution_config(mode, type, names[0]);
                auto created = BiomeItemDistribution::create(fixture.root(), config, SEED);
                ASSERT_TRUE(created) << created.error().what();
                EXPECT_EQ(created->mode(), expectedMode);
                auto stored = created->to_json();
                ASSERT_TRUE(stored) << stored.error().what();
                auto canonicalMode = stored->get_string("mode");
                ASSERT_TRUE(canonicalMode) << canonicalMode.error().what();
                auto loweredMode = String(mode).to_lower();
                ASSERT_TRUE(loweredMode) << loweredMode.error().what();
                EXPECT_EQ(*canonicalMode, *loweredMode);
                auto canonicalType = stored->get_string("distribution");
                ASSERT_TRUE(canonicalType) << canonicalType.error().what();
                auto loweredType = String(type).to_lower();
                ASSERT_TRUE(loweredType) << loweredType.error().what();
                EXPECT_EQ(*canonicalType, *loweredType);
                auto repeated = BiomeItemDistribution::create(fixture.root(), config, SEED);
                ASSERT_TRUE(repeated) << repeated.error().what();
                auto repeatedStore = repeated->to_json();
                ASSERT_TRUE(repeatedStore) << repeatedStore.error().what();
                EXPECT_EQ(*repeatedStore, *stored);

                auto mixedModeStore = stored->set("mode", mode);
                ASSERT_TRUE(mixedModeStore) << mixedModeStore.error().what();
                auto mixedStore = mixedModeStore->set("distribution", type);
                ASSERT_TRUE(mixedStore) << mixedStore.error().what();
                auto restored = BiomeItemDistribution::create(**assets, *mixedStore);
                ASSERT_TRUE(restored) << restored.error().what();
                EXPECT_EQ(restored->mode(), expectedMode);
                auto restoredStore = restored->to_json();
                ASSERT_TRUE(restoredStore) << restoredStore.error().what();
                EXPECT_EQ(*restoredStore, *stored);
                EXPECT_EQ(created->size(), 3u);
                EXPECT_EQ(restored->size(), 3u);
                unsigned placements = 0;
                for (int x = -32; x <= 32; ++x) {
                    auto originalItem = created->item_to_place(x, 17);
                    ASSERT_TRUE(originalItem) << originalItem.error().what();
                    auto restoredItem = restored->item_to_place(x, 17);
                    ASSERT_TRUE(restoredItem) << restoredItem.error().what();
                    ASSERT_EQ(originalItem->has_value(), restoredItem->has_value());
                    if (!*originalItem)
                        continue;
                    ++placements;
                    EXPECT_EQ((**originalItem).position, (**restoredItem).position);
                    EXPECT_EQ((**originalItem).priority, (**restoredItem).priority);
                    auto originalJson = variant_from_biome_item((**originalItem).item);
                    ASSERT_TRUE(originalJson) << originalJson.error().what();
                    auto restoredJson = variant_from_biome_item((**restoredItem).item);
                    ASSERT_TRUE(restoredJson) << restoredJson.error().what();
                    EXPECT_EQ(*originalJson, *restoredJson);
                }
                EXPECT_GT(placements, 0u);
            }
        }
    });

const GameTestRegistration
    MICRO_NAMES("BiomePlacement", "RejectEmptyMicroDungeonSelections", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        if (!fixture.check(bool(assets), "load biome assets"))
            return;
        for (Json names : std::array<Json, 2>{JsonArray{}, JsonArray{"valid", ""}}) {
            Json config = JsonObject{{"mode", "floor"},
                                     {"type", "microdungeon"},
                                     {"variants", 1},
                                     {"microdungeons", names},
                                     {"distribution",
                                      JsonObject{{"type", "random"}, {"blockProbability", 1}}}};
            fixture.check(!BiomeItemDistribution::create(fixture.root(), config, 42),
                          "reject unselectable names in config");
            fixture.check(!variant_to_biome_item(**assets, JsonArray{"microDungeon", names}),
                          "reject unselectable names in storage");
        }
    });

const GameTestRegistration EMPTY_RANDOM(
    "BiomePlacement", "EmptyRandomPoolDoesNotPlaceDefaultGrass", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        Json config =
            JsonObject{{"mode", "floor"},
                       {"type", "object"},
                       {"variants", 0},
                       {"distribution", JsonObject{{"type", "random"}, {"blockProbability", 1}}}};
        auto distribution = BiomeItemDistribution::create(root, config, 42);
        ASSERT_TRUE(distribution);
        auto item = distribution->item_at(0, 0);
        ASSERT_TRUE(item);
        EXPECT_FALSE(*item);
        auto stored = distribution->to_json();
        ASSERT_TRUE(stored);
        // Old worlds can contain arbitrary octaves in the unused density function.
        auto legacy = stored->set_path("densityFunction.octaves", -1);
        ASSERT_TRUE(legacy);
        auto restored = BiomeItemDistribution::create(**assets, *legacy);
        ASSERT_TRUE(restored);
        auto placement = restored->item_to_place(0, 0);
        ASSERT_TRUE(placement);
        EXPECT_FALSE(*placement);
        for (auto count : std::array<Json, 3>{-1, std::int64_t{1} << 31, 0.5}) {
            auto invalid = config.set("variants", count);
            ASSERT_TRUE(invalid);
            EXPECT_FALSE(BiomeItemDistribution::create(root, *invalid, 42));
        }
    });

const GameTestRegistration
    PERIODIC_LIMITS("BiomePlacement", "PeriodicCoordinateLimits", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = distribution_config("floor", "periodic", "unused");
        auto original = BiomeItemDistribution::create(fixture.root(), config, 42);
        ASSERT_TRUE(original);
        auto stored = original->to_json();
        ASSERT_TRUE(stored);
        auto sample = [&](int x, int offset, int modulus) -> std::expected<bool, StarException> {
            auto adjusted = stored->set("modulus", modulus);
            if (!adjusted)
                return std::unexpected(std::move(adjusted.error()));
            adjusted = adjusted->set("modulusOffset", offset);
            if (!adjusted)
                return std::unexpected(std::move(adjusted.error()));
            for (std::string_view field : {"densityFunction", "modulusDistortion"}) {
                auto noise = adjusted->get(field);
                if (!noise)
                    return std::unexpected(std::move(noise.error()));
                noise = noise->set("frequency", 0);
                if (!noise)
                    return std::unexpected(std::move(noise.error()));
                noise = noise->set("bias", field == "densityFunction" ? 1 : 0);
                if (!noise)
                    return std::unexpected(std::move(noise.error()));
                adjusted = adjusted->set(field, std::move(*noise));
                if (!adjusted)
                    return std::unexpected(std::move(adjusted.error()));
            }
            auto distribution = BiomeItemDistribution::create(**assets, *adjusted);
            if (!distribution)
                return std::unexpected(std::move(distribution.error()));
            auto item = distribution->item_at(x, 0);
            if (!item)
                return std::unexpected(std::move(item.error()));
            return item->has_value();
        };
        EXPECT_EQ(sample(0, 0, 1), true);
        EXPECT_FALSE(sample(1, std::numeric_limits<int>::max(), 1).has_value());
        EXPECT_FALSE(sample(0, std::numeric_limits<int>::max(), 1).has_value());
        EXPECT_EQ(sample(0, std::numeric_limits<int>::min(), -1), true);
    });

const GameTestRegistration STORED_IDS(
    "BiomePlacement", "StoredIdsRejectTruncationAndRetainSentinels", [](GameTest& fixture) {
        Biome biome;
        auto store = biome.to_json();
        ASSERT_TRUE(store);
        for (std::string_view field : {"mainBlock", "materialHueShift", "subBlocks", "ores"}) {
            auto value = [&](Json number) -> Json {
                if (field == "subBlocks")
                    return JsonArray{number};
                if (field == "ores")
                    return JsonArray{JsonArray{number, 1}};
                return number;
            };
            int maximum = field == "materialHueShift" ? 255 : 65535;
            auto allowed = store->set(field, value(maximum));
            ASSERT_TRUE(allowed);
            auto restored = Biome::create(fixture.root(), *allowed);
            ASSERT_TRUE(restored) << restored.error().what();
            auto saved = restored->to_json();
            ASSERT_TRUE(saved);
            EXPECT_EQ(saved->get(field), value(maximum));
            for (auto invalid : std::array<Json, 3>{-1, maximum + 1, 0.5}) {
                auto bad = store->set(field, value(invalid));
                ASSERT_TRUE(bad);
                EXPECT_FALSE(Biome::create(fixture.root(), *bad));
            }
        }
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto placeables = biome.surfacePlaceables.to_json();
        ASSERT_TRUE(placeables);
        for (std::string_view field : {"grassMod", "ceilingGrassMod"}) {
            auto overflow = placeables->set(field, 65536);
            ASSERT_TRUE(overflow);
            EXPECT_FALSE(BiomePlaceables::create(**assets, *overflow));
        }
    });

Json layout_record(JsonArray layers, JsonArray biomes = {}) {
    return JsonObject{{"worldSize", JsonArray{64, 64}},
                      {"biomes", std::move(biomes)},
                      {"terrainSelectors", JsonArray{}},
                      {"layers", std::move(layers)},
                      {"regionBlending", 1},
                      {"playerStartSearchRegions", JsonArray{}}};
}

Json layer_record(int yStart, JsonArray boundaries, JsonArray cells) {
    return JsonObject{{"yStart", yStart},
                      {"boundaries", std::move(boundaries)},
                      {"cells", std::move(cells)}};
}

const GameTestRegistration LAYOUT_GEOMETRY(
    "BiomePlacement", "WorldLayoutRejectsInvalidGeometryAndKeepsLegacyCells",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto cell = WorldRegion().to_json();
        JsonArray legacyLayers{
            layer_record(0, JsonArray{0, 32, 32, 64}, JsonArray{cell, cell, cell, cell, cell}),
            layer_record(64, {}, JsonArray{cell}),
            layer_record(64, {}, JsonArray{cell})};
        auto stored = layout_record(legacyLayers);
        auto legacy = WorldLayout::create(root, stored);
        ASSERT_TRUE(legacy) << legacy.error().what();
        auto saved = (*legacy)->to_json();
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(saved->get("layers"), Json(legacyLayers));
        EXPECT_TRUE(WorldLayout::create(root, layout_record({})));

        for (Json badSize : {JsonArray{64}, JsonArray{64, 64, 64}, JsonArray{0, 64},
                             JsonArray{64, -1}, JsonArray{64.5, 64}, JsonArray{4294967360LL, 64}}) {
            auto invalid = stored.set("worldSize", std::move(badSize));
            ASSERT_TRUE(invalid);
            EXPECT_FALSE(WorldLayout::create(root, *invalid));
        }
        for (auto const& badLayers : {
                 JsonArray{layer_record(0, {}, {})},
                 JsonArray{layer_record(0, JsonArray{12}, JsonArray{cell})},
                 JsonArray{layer_record(0, {}, JsonArray{cell, cell})},
                 JsonArray{layer_record(0, JsonArray{-1}, JsonArray{cell, cell})},
                 JsonArray{layer_record(0, JsonArray{65}, JsonArray{cell, cell})},
                 JsonArray{layer_record(0, JsonArray{4294967296LL}, JsonArray{cell, cell})},
                 JsonArray{layer_record(0, JsonArray{12.5}, JsonArray{cell, cell})},
                 JsonArray{layer_record(0, JsonArray{32, 31}, JsonArray{cell, cell, cell})},
                 JsonArray{layer_record(1, {}, JsonArray{cell}),
                           layer_record(0, {}, JsonArray{cell})},
                 JsonArray{layer_record(-1, {}, JsonArray{cell})},
                 JsonArray{layer_record(65, {}, JsonArray{cell})}}) {
            EXPECT_FALSE(WorldLayout::create(root, layout_record(badLayers)));
        }

        auto distinct = cell.set("oceanLiquidLevel", -1);
        ASSERT_TRUE(distinct);
        auto split = layer_record(0, JsonArray{32}, JsonArray{cell, *distinct});
        auto mismatchedMarker = split.set("wrapsSharedRegion", true);
        ASSERT_TRUE(mismatchedMarker);
        EXPECT_TRUE(WorldLayout::create(root, layout_record(JsonArray{split})));
        EXPECT_FALSE(WorldLayout::create(root, layout_record(JsonArray{*mismatchedMarker})));
        auto oneCellMarker = layer_record(0, {}, JsonArray{cell}).set("wrapsSharedRegion", true);
        ASSERT_TRUE(oneCellMarker);
        EXPECT_FALSE(WorldLayout::create(root, layout_record(JsonArray{*oneCellMarker})));
        auto nullMarker = split.set("wrapsSharedRegion", Json());
        ASSERT_TRUE(nullMarker);
        EXPECT_FALSE(WorldLayout::create(root, layout_record(JsonArray{*nullMarker})));
    });

const GameTestRegistration LAYOUT_IDS(
    "BiomePlacement", "WorldLayoutRejectsNarrowedAndOutOfCatalogIds", [](GameTest& fixture) {
        WorldRegion initial;
        initial.subBlockSelectorIndexes.push_back(0);
        initial.foregroundOreSelectorIndexes.push_back(0);
        initial.backgroundOreSelectorIndexes.push_back(0);
        auto cell = initial.to_json();
        auto load = [&](Json const& encoded) {
            return WorldLayout::create(
                fixture.root(), layout_record(JsonArray{layer_record(0, {}, JsonArray{encoded})}));
        };
        auto zero = load(cell);
        ASSERT_TRUE(zero) << zero.error().what();
        auto weighting = (*zero)->get_weighting(32, 32);
        ASSERT_FALSE(weighting.empty());
        auto const& region = weighting[0].region.get();
        EXPECT_EQ(region.blockBiomeIndex, NULL_BIOME_INDEX);
        EXPECT_EQ(region.terrainSelectorIndex, NULL_TERRAIN_SELECTOR_INDEX);
        EXPECT_EQ(region.subBlockSelectorIndexes, List<TerrainSelectorIndex>{0});

        struct IdField {
            std::string_view name;
            std::int64_t max;
            bool array = false;
            bool catalog = true;
        };
        constexpr std::int64_t SELECTOR_MAX = std::numeric_limits<TerrainSelectorIndex>::max();
        for (auto field : {IdField{"blockBiomeIndex", 255}, IdField{"environmentBiomeIndex", 255},
                           IdField{"terrainSelectorIndex", SELECTOR_MAX},
                           IdField{"foregroundCaveSelectorIndex", SELECTOR_MAX},
                           IdField{"backgroundCaveSelectorIndex", SELECTOR_MAX},
                           IdField{"subBlockSelectorIndexes", SELECTOR_MAX, true},
                           IdField{"foregroundOreSelectorIndexes", SELECTOR_MAX, true},
                           IdField{"backgroundOreSelectorIndexes", SELECTOR_MAX, true},
                           IdField{"caveLiquid", 255, false, false},
                           IdField{"oceanLiquid", 255, false, false}}) {
            SCOPED_TRACE(field.name);
            auto encode = [&](Json id) -> Json {
                if (field.array)
                    return JsonArray{std::move(id)};
                return id;
            };
            auto upper = cell.set(field.name, encode(field.max));
            ASSERT_TRUE(upper);
            auto decoded = WorldRegion::create(*upper);
            ASSERT_TRUE(decoded) << decoded.error().what();
            EXPECT_EQ(decoded->to_json().get(field.name), encode(field.max));
            for (auto invalid : std::array<Json, 3>{-1, 0.5, field.max + 1}) {
                auto narrowed = cell.set(field.name, encode(std::move(invalid)));
                ASSERT_TRUE(narrowed);
                EXPECT_FALSE(WorldRegion::create(*narrowed));
            }
            if (field.catalog) {
                auto missing = cell.set(field.name, encode(1));
                ASSERT_TRUE(missing);
                EXPECT_FALSE(load(*missing));
            }
        }
    });

const GameTestRegistration LAYOUT_BIOME_CAPACITY(
    "BiomePlacement", "WorldLayoutRegistersLastBiomeWithoutLeakingRejectedAdd",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            String(R"({"name":"layout-codec-biome","mainBlock":"dirt","subBlocks":["dirt"]})"),
            File::relative_to(overlay, "layout-codec.biome")));
        ASSERT_TRUE(File::write_file(
            String(R"({"name":"layout-codec-flat","type":"flatSurface"})"),
            File::relative_to(overlay, "layout-codec.terrain")));

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();

        constexpr BiomeIndex LAST_ID = std::numeric_limits<BiomeIndex>::max();
        auto base = Biome().to_json();
        ASSERT_TRUE(base) << base.error().what();
        WorldRegion region;
        region.blockBiomeIndex = LAST_ID - 1;
        auto initial = layout_record(JsonArray{layer_record(0, {}, JsonArray{region.to_json()})},
                                     JsonArray(LAST_ID - 1, *base));
        auto layout = WorldLayout::create(**root, initial);
        ASSERT_TRUE(layout) << layout.error().what();

        TerrestrialWorldParameters parameters;
        parameters.worldSize = Vec2U{64, 64};
        auto inserted = (*layout)->add_biome_region(parameters, 42, {16, 16}, "layout-codec-biome",
                                                    "layout-codec-flat", 7);
        ASSERT_TRUE(inserted) << inserted.error().what();
        auto sample = (*layout)->get_weighting(16, 16);
        ASSERT_FALSE(sample.empty());
        auto const& insertedRegion = sample[0].region.get();
        EXPECT_EQ(insertedRegion.blockBiomeIndex, LAST_ID);
        EXPECT_EQ(insertedRegion.environmentBiomeIndex, NULL_BIOME_INDEX);
        ASSERT_EQ(insertedRegion.subBlockSelectorIndexes.size(), 1u);
        EXPECT_EQ(insertedRegion.subBlockSelectorIndexes[0], 1u);
        auto beforeFailure = (*layout)->to_json();
        ASSERT_TRUE(beforeFailure) << beforeFailure.error().what();
        auto lastBiome = (*layout)->get_biome(LAST_ID);
        ASSERT_TRUE(lastBiome) << lastBiome.error().what();
        EXPECT_EQ(lastBiome->get()->baseName, "layout-codec-biome");

        EXPECT_FALSE((*layout)->add_biome_region(parameters, 42, {48, 16}, "layout-codec-biome",
                                                "layout-codec-flat", 7));
        auto afterFailure = (*layout)->to_json();
        ASSERT_TRUE(afterFailure) << afterFailure.error().what();
        EXPECT_EQ(*afterFailure, *beforeFailure);

        auto reloaded = WorldLayout::create(**root, *beforeFailure);
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        auto lastReloaded = (*reloaded)->get_biome(LAST_ID);
        auto restoredSample = (*reloaded)->get_weighting(16, 16);
        ASSERT_FALSE(restoredSample.empty());
        EXPECT_EQ(restoredSample[0].region.get().blockBiomeIndex, LAST_ID);
        ASSERT_TRUE(lastReloaded) << lastReloaded.error().what();
        EXPECT_EQ(lastReloaded->get()->baseName, "layout-codec-biome");
        auto oversized = beforeFailure->set("biomes", JsonArray(std::size_t(LAST_ID) + 1, *base));
        ASSERT_TRUE(oversized);
        EXPECT_FALSE(WorldLayout::create(**root, *oversized));
    });

const GameTestRegistration REJECTED_NAMES(
    "BiomePlacement", "FactoriesPreserveNameErrorsAndFirstError", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        for (auto bad :
             {String("unknown"), String("日本語"), String(std::string_view("floor\0", 6))}) {
            auto configMode =
                BiomeItemDistribution::create(fixture.root(), JsonObject{{"mode", bad}}, 42);
            ASSERT_FALSE(configMode);
            EXPECT_TRUE(configMode.error().is<MapException>());
            auto storeMode = BiomeItemDistribution::create(**assets, JsonObject{{"mode", bad}});
            ASSERT_FALSE(storeMode);
            EXPECT_TRUE(storeMode.error().is<MapException>());
            auto configType = BiomeItemDistribution::create(fixture.root(),
                                                            JsonObject{{"distribution",
                                                                        JsonObject{{"type", bad}}}},
                                                            42);
            ASSERT_FALSE(configType);
            EXPECT_TRUE(configType.error().is<MapException>());
            auto storeType =
                BiomeItemDistribution::create(**assets,
                                              JsonObject{{"mode", "floor"}, {"distribution", bad}});
            ASSERT_FALSE(storeType);
            EXPECT_TRUE(storeType.error().is<MapException>());
        }
        String invalid(std::string_view("floor\xff", 6));
        auto configMode =
            BiomeItemDistribution::create(fixture.root(), JsonObject{{"mode", invalid}}, 42);
        ASSERT_FALSE(configMode);
        EXPECT_TRUE(configMode.error().is<UnicodeException>());
        auto storeType =
            BiomeItemDistribution::create(**assets,
                                          JsonObject{{"mode", "floor"}, {"distribution", invalid}});
        ASSERT_FALSE(storeType);
        EXPECT_TRUE(storeType.error().is<UnicodeException>());
    });

void check_plant_root_adjustment(GameTest& fixture, bool dungeonPlacement) {
    constexpr Vec2U SIZE{96, 96};
    constexpr int Y = 48;
    constexpr std::array ANCHORS{8, 40, 72};

    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::write_file(
        String(R"({"name":"root-adjustment-bush","ephemeral":false,"mods":[""],
                   "shapes":[{"base":"root-adjustment-bush.png"}]})"),
        File::relative_to(overlay, "root-adjustment-bush.bush")));
    ASSERT_TRUE(File::write_file(
        String(R"([{"op":"add","path":"/biomeTransitionThreshold","value":0}])"),
        File::relative_to(overlay, "world_template.config.patch")));
    Image image(3 * TILE_PIXELS, TILE_PIXELS, PixelFormat::RGBA32);
    for (unsigned y = 0; y < image.height(); ++y)
        for (unsigned x = 0; x < image.width(); ++x)
            ASSERT_TRUE(image.set(x, y, Vec4B{120, 80, 40, 255}));
    Buffer png;
    ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
    ASSERT_TRUE(File::write_file(png.take_data(),
                                 File::relative_to(overlay, "root-adjustment-bush.png")));

    auto settings = fixture.root_settings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(*directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    auto rootResult = Root::create(std::move(settings));
    ASSERT_TRUE(rootResult) << rootResult.error().what();
    auto& root = **rootResult;
    auto materials = root.material_database();
    ASSERT_TRUE(materials) << materials.error().what();
    auto dirt = (*materials)->material_id("dirt");
    ASSERT_TRUE(dirt) << dirt.error().what();
    auto assets = root.assets();
    ASSERT_TRUE(assets) << assets.error().what();

    auto bushes = BiomeItemDistribution::create(
        root,
        JsonObject{{"type", "bush"},
                   {"bushes", JsonArray{JsonObject{{"name", "root-adjustment-bush"},
                                                  {"baseHueShiftMax", 0},
                                                  {"modHueShiftMax", 0}}}},
                   {"distribution", JsonObject{{"type", "periodic"}, {"modulus", 32}}}},
        42);
    ASSERT_TRUE(bushes) << bushes.error().what();
    auto stored = bushes->to_json();
    ASSERT_TRUE(stored) << stored.error().what();
    auto adjusted = stored->set("modulusOffset", -ANCHORS.front());
    ASSERT_TRUE(adjusted) << adjusted.error().what();
    auto distribution = BiomeItemDistribution::create(**assets, *adjusted);
    ASSERT_TRUE(distribution) << distribution.error().what();

    auto terrain = [&](int height) {
        return JsonObject{{"type", "flatSurface"},
                          {"config", JsonObject{}},
                          {"parameters", JsonObject{{"worldWidth", SIZE[0]},
                                                    {"baseHeight", height},
                                                    {"seed", 42},
                                                    {"commonality", 1}}}};
    };
    WorldRegion region;
    region.blockBiomeIndex = region.environmentBiomeIndex = 1;
    region.regionLiquids = {};
    region.terrainSelectorIndex = 1;
    auto high = region.to_json();
    region.terrainSelectorIndex = 2;
    auto low = region.to_json();
    // At a high/low boundary the blended surface is Y. Each accepted anchor
    // has dirt beneath columns 0 and 2, but a one-tile dip beneath column 1.
    // At the last anchor the dip extends through column 2, outside adjustment.
    JsonObject layer{{"yStart", 0},
                     {"boundaries", JsonArray{ANCHORS[0], ANCHORS[0] + 2,
                                              ANCHORS[1], ANCHORS[1] + 2, ANCHORS[2]}},
                     {"cells", JsonArray{high, low, high, low, high, low}}};
    auto layout = [&](Biome const& biome) {
        return biome.to_json().and_then([&](Json const& biomeStore) {
            return WorldLayout::create(root,
                                       JsonObject{{"worldSize", JsonArray{SIZE[0], SIZE[1]}},
                                                  {"biomes", JsonArray{biomeStore}},
                                                  {"terrainSelectors",
                                                   JsonArray{terrain(Y + 1), terrain(Y - 1)}},
                                                  {"layers", JsonArray{layer}},
                                                  {"regionBlending", 1},
                                                  {"playerStartSearchRegions", JsonArray{}}});
        });
    };
    Biome biome;
    biome.mainBlock = *dirt;
    biome.surfacePlaceables.itemDistributions.push_back(std::move(*distribution));
    auto plantedLayout = layout(biome);
    ASSERT_TRUE(plantedLayout) << plantedLayout.error().what();
    if (dungeonPlacement)
        biome.surfacePlaceables.itemDistributions.clear();
    auto initialLayout = dungeonPlacement ? layout(biome) : plantedLayout;
    ASSERT_TRUE(initialLayout) << initialLayout.error().what();

    auto worldTemplate = WorldTemplate::create(root, SIZE);
    ASSERT_TRUE(worldTemplate) << worldTemplate.error().what();
    (*worldTemplate)->set_world_layout(std::move(*initialLayout));
    for (int x : ANCHORS) {
        SCOPED_TRACE(x);
        for (int dx = 0; dx != 3; ++dx) {
            auto space = (*worldTemplate)->block_info(x + dx, Y);
            auto support = (*worldTemplate)->block_info(x + dx, Y - 1);
            ASSERT_TRUE(space && support);
            ASSERT_EQ(space->foreground, EMPTY_MATERIAL_ID);
            ASSERT_EQ(support->foreground,
                      dx == 0 || (dx == 2 && x != ANCHORS.back()) ? *dirt : EMPTY_MATERIAL_ID);
        }
    }
    auto file = File::ephemeral_file(root.random());
    ASSERT_TRUE(file) << file.error().what();
    auto worldResult = WorldServer::create(root, *worldTemplate, *file);
    ASSERT_TRUE(worldResult) << worldResult.error().what();
    auto& world = **worldResult;
    auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
    for (int x : ANCHORS) {
        auto generated = world.generate_region(RectI::with_size({x, Y - 1}, {3, 2}));
        ASSERT_TRUE(generated) << generated.error().what();
    }
    if (dungeonPlacement) {
        (*worldTemplate)->set_world_layout(std::move(*plantedLayout));
        DungeonGeneratorWorld dungeon(world, false);
        for (int x : ANCHORS) {
            auto placed = dungeon.place_surface_biome_items({x, Y});
            ASSERT_TRUE(placed) << placed.error().what();
        }
    }

    for (int x : ANCHORS) {
        SCOPED_TRACE(x);
        Vec2I pos{x, Y};
        bool accepted = x != ANCHORS.back();
        auto plants = world.at_tile<Plant>(pos);
        ASSERT_TRUE(plants) << plants.error().what();
        if (accepted) {
            ASSERT_EQ(plants->size(), 1u);
            EXPECT_EQ((*plants)[0]->tile_position(), pos);
        } else {
            EXPECT_TRUE(plants->empty());
        }
        for (int dx = 0; dx != 3; ++dx) {
            auto tile = world.get_server_tile(pos + Vec2I{dx, -1});
            ASSERT_TRUE(tile) << tile.error().what();
            EXPECT_EQ(tile->get().foreground, accepted || dx == 0 ? *dirt : EMPTY_MATERIAL_ID);
            EXPECT_EQ(tile->get().rootSource,
                      accepted ? std::optional{pos} : std::nullopt);
        }
    }
}

const GameTestRegistration DUNGEON_PLANT_ROOTS(
    "BiomePlacement", "DungeonPlantAdjustsLocalRootsOnly",
    [](GameTest& fixture) { check_plant_root_adjustment(fixture, true); });

const GameTestRegistration NATURAL_PLANT_ROOTS(
    "BiomePlacement", "NaturalPlantAdjustsLocalRootsOnly",
    [](GameTest& fixture) { check_plant_root_adjustment(fixture, false); });

}  // namespace
