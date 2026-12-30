import star.json;
import star.json_codec;
import star.id_map;
import star.string;
import star.game_types;
import star.io_device;
import std;
import star.set;
import star.ordered_map;
import star.casting;
import star.list;
import star.random;
import star.perlin;
import star.hash;
import star.map;
import star.ref_ptr;
import star.logging;
import star.world_geometry;
import star.entity;
import star.entity_map;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.world_tiles;
import star.item_descriptor;
import star.tile_entity;
import star.biome;
import star.biome_placement;
import star.world_storage;
import star.world_services;
import star.world;
import star.world_server;
import star.world_template;
import star.root;
import star.game_test;
import star.file;
import star.algorithm;
import star.vector;
import star.json_extra;
import star.material_types;
import star.material_database;
import star.world_generation;
import star.rect;
import star.object;
import star.object_database;
import star.format;
import star.game_timers;

#include "gtest/gtest.h"

import star.test_world_server;

using namespace Star;

namespace {
constexpr Vec2U TOPOLOGY_WORLD_SIZE{128, 128};

Json topology_layer(int start, JsonArray boundaries, std::initializer_list<BiomeIndex> biomes) {
    JsonArray cells;
    for (auto biome : biomes) {
        WorldRegion region;
        region.blockBiomeIndex = biome;
        region.environmentBiomeIndex = biome;
        region.regionLiquids = {};
        cells.push_back(region.to_json());
    }
    return JsonObject{{"yStart", start},
                      {"boundaries", std::move(boundaries)},
                      {"cells", std::move(cells)}};
}

std::expected<std::shared_ptr<WorldLayout>, StarException> topology_layout(Root& root,
                                                                           JsonArray layers) {
    auto biome = Biome{}.to_json();
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    return WorldLayout::create(root, JsonObject{{"worldSize", JsonArray{TOPOLOGY_WORLD_SIZE[0],
                                                                        TOPOLOGY_WORLD_SIZE[1]}},
                                                {"biomes", JsonArray{*biome, *biome}},
                                                {"terrainSelectors", JsonArray{}},
                                                {"layers", std::move(layers)},
                                                {"regionBlending", 0},
                                                {"playerStartSearchRegions", JsonArray{}}});
}

const GameTestRegistration LAYOUT_ADD_REGION(
    "WorldLayoutTopology", "AddsAtWrappedCoordinatesAndTheExactLayerStart", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto layout = [&] {
            return topology_layout(root, {topology_layer(16, {}, {2}),
                                          topology_layer(64, {32, 32, 80}, {1, 1, 2, 1})});
        };
        auto parameters = std::make_shared<TerrestrialWorldParameters>();
        parameters->worldSize = TOPOLOGY_WORLD_SIZE;
        parameters->coreLayer.layerMinHeight = 16;
        parameters->coreLayer.layerBaseHeight = 16;
        parameters->subsurfaceLayer.layerMinHeight = 32;
        parameters->surfaceLayer.layerMinHeight = 64;
        parameters->surfaceLayer.layerBaseHeight = 64;
        parameters->atmosphereLayer.layerMinHeight = 100;
        parameters->spaceLayer.layerMinHeight = 116;
        for (auto layer : {std::ref(parameters->coreLayer), std::ref(parameters->subsurfaceLayer),
                           std::ref(parameters->surfaceLayer),
                           std::ref(parameters->atmosphereLayer), std::ref(parameters->spaceLayer)})
            layer.get().primaryRegion.biome = "garden";

        std::optional<Json> canonical;
        for (int x : {0, -128, 128}) {
            SCOPED_TRACE(x);
            auto worldLayout = layout();
            ASSERT_TRUE(worldLayout) << worldLayout.error().what();
            auto& regions = **worldLayout;
            auto preview = regions.preview_add_biome_region({x, 64}, 9);
            ASSERT_TRUE(preview) << preview.error().what();
            EXPECT_EQ(*preview, (List<RectI>{RectI{-4, 64, 5, 128}}));
            auto applied =
                regions.add_biome_region(*parameters, 42, {x, 64}, "garden", "largeClumps", 9);
            ASSERT_TRUE(applied) << applied.error().what();
            auto stored = regions.to_json();
            ASSERT_TRUE(stored) << stored.error().what();
            auto layers = stored->get<JsonArray>("layers");
            ASSERT_TRUE(layers);
            EXPECT_EQ((*layers)[0].get<JsonArray>("boundaries").value(), JsonArray{});
            EXPECT_EQ((*layers)[1].get<JsonArray>("boundaries").value(),
                      (JsonArray{5, 32, 32, 80, 124}));
            for (int sample : {2, 126}) {
                auto weighting = regions.get_weighting(sample, 64);
                ASSERT_FALSE(weighting.empty());
                EXPECT_EQ(weighting.front().region.get().blockBiomeIndex, 3);
            }
            if (canonical)
                EXPECT_EQ(*stored, *canonical);
            else
                canonical = std::move(*stored);
        }

        // The selected X is an existing boundary and is followed by a zero-width cell.
        auto oneColumn = layout();
        ASSERT_TRUE(oneColumn);
        auto& regions = **oneColumn;
        auto preview = regions.preview_add_biome_region({32, 64}, 1);
        ASSERT_TRUE(preview);
        EXPECT_EQ(*preview, (List<RectI>{RectI{31, 64, 32, 128}}));
        auto applied =
            regions.add_biome_region(*parameters, 42, {32, 64}, "garden", "largeClumps", 1);
        ASSERT_TRUE(applied) << applied.error().what();
        for (auto [pos, index] : {std::pair{Vec2I{31, 64}, 1}, std::pair{Vec2I{32, 64}, 3},
                                  std::pair{Vec2I{33, 64}, 2}, std::pair{Vec2I{32, 63}, 2}}) {
            auto weighting = regions.get_weighting(pos[0], pos[1]);
            ASSERT_FALSE(weighting.empty());
            EXPECT_EQ(weighting.front().region.get().blockBiomeIndex, index);
        }

        auto before = regions.to_json();
        ASSERT_TRUE(before);
        auto noWidth = regions.preview_add_biome_region({32, 64}, 0);
        ASSERT_TRUE(noWidth);
        EXPECT_TRUE(noWidth->empty());
        ASSERT_TRUE(regions.add_biome_region(*parameters, 42, {32, 64}, "not-a-biome", "", 0));
        auto after = regions.to_json();
        ASSERT_TRUE(after);
        EXPECT_EQ(*after, *before);

        auto worldTemplate = WorldTemplate::create(root, TOPOLOGY_WORLD_SIZE);
        ASSERT_TRUE(worldTemplate);
        auto configured = (*worldTemplate)->set_world_parameters(parameters);
        ASSERT_TRUE(configured) << configured.error().what();
        EXPECT_FALSE((*worldTemplate)->preview_add_biome_region({32, 64}, 9));
        EXPECT_FALSE((*worldTemplate)->preview_expand_biome_region({32, 64}, 9));
        EXPECT_FALSE((*worldTemplate)->add_biome_region({32, 64}, "garden", "largeClumps", 9));
        EXPECT_FALSE((*worldTemplate)->expand_biome_region({32, 64}, 9));
        (*worldTemplate)->set_world_layout(*oneColumn);
        EXPECT_TRUE((*worldTemplate)->in_surface_layer({-128, 64}));
        EXPECT_FALSE((*worldTemplate)->in_surface_layer({128, 63}));
        auto belowFirst = regions.preview_add_biome_region({32, -1}, 1);
        ASSERT_TRUE(belowFirst);
        EXPECT_EQ(*belowFirst, (List<RectI>{RectI{31, 16, 32, 64}}));

        auto full = regions.preview_add_biome_region({32, 64}, 150);
        ASSERT_TRUE(full);
        EXPECT_EQ(*full, (List<RectI>{RectI{0, 64, 128, 128}}));
        ASSERT_TRUE(
            regions.add_biome_region(*parameters, 42, {32, 64}, "garden", "largeClumps", 150));
        auto filled = regions.get_weighting(127, 64);
        ASSERT_FALSE(filled.empty());
        EXPECT_EQ(filled.front().region.get().blockBiomeIndex, 4);

        auto empty = topology_layout(root, {});
        ASSERT_TRUE(empty);
        (*worldTemplate)->set_world_layout(*empty);
        EXPECT_FALSE((*worldTemplate)->in_surface_layer({0, 64}));
        EXPECT_FALSE((*empty)->find_layer_and_cell(0, 64));
        EXPECT_FALSE((*empty)->set_layer_environment_biome({0, 64}));
        auto emptyAdd = (*empty)->preview_add_biome_region({0, 64}, 9);
        auto emptyExpand = (*empty)->preview_expand_biome_region({0, 64}, 9);
        ASSERT_TRUE(emptyAdd && emptyExpand);
        EXPECT_TRUE(emptyAdd->empty());
        EXPECT_TRUE(emptyExpand->empty());
    });

const GameTestRegistration LAYOUT_INDEPENDENT_ENDS(
    "WorldLayoutTopology", "LegacyEqualSeamEndsExpandIndependentlyAndCanFillTheLayer",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto legacy = topology_layout(root, {topology_layer(16, {}, {1}),
                                             topology_layer(64, {20, 90}, {1, 2, 1})});
        ASSERT_TRUE(legacy) << legacy.error().what();
        // The two ends have identical stored fields, but neither legacy nor newly stored
        // independent regions should be interpreted as sharing the whole wrapped span.
        auto saved = (*legacy)->to_json();
        ASSERT_TRUE(saved);
        auto reloaded = WorldLayout::create(root, *saved);
        ASSERT_TRUE(reloaded) << reloaded.error().what();

        List<RectI> const leftAdded{RectI{20, 64, 30, 128}, RectI{-10, 64, 0, 128}};
        List<RectI> const rightAdded{RectI{128, 64, 129, 128}, RectI{89, 64, 90, 128}};
        for (auto const& layout : {*legacy, *reloaded}) {
            auto left = layout->preview_expand_biome_region({5 - 128, 64}, 40);
            auto right = layout->preview_expand_biome_region({100 + 128, 64}, 40);
            ASSERT_TRUE(left && right);
            EXPECT_EQ(*left, leftAdded);
            EXPECT_EQ(*right, rightAdded);
        }
        ASSERT_TRUE((*legacy)->expand_biome_region({5 - 128, 64}, 40));
        auto grown = (*legacy)->to_json();
        ASSERT_TRUE(grown);
        auto grownLayers = grown->get<JsonArray>("layers");
        ASSERT_TRUE(grownLayers);
        EXPECT_EQ((*grownLayers)[1].get<JsonArray>("boundaries").value(), (JsonArray{30, 90, 118}));

        auto full = (*reloaded)->preview_expand_biome_region({50, 64}, 150);
        ASSERT_TRUE(full);
        EXPECT_EQ(*full, (List<RectI>{RectI{0, 64, 128, 128}}));
        ASSERT_TRUE((*reloaded)->expand_biome_region({50, 64}, 150));
        auto fullLayout = (*reloaded)->to_json();
        ASSERT_TRUE(fullLayout);
        auto layers = fullLayout->get<JsonArray>("layers");
        ASSERT_TRUE(layers);
        EXPECT_EQ((*layers)[1].get<JsonArray>("boundaries").value(), JsonArray{});
        EXPECT_EQ((*layers)[1].get<JsonArray>("cells").value().size(), 1);
        for (int x : {0, 50, 127}) {
            auto weighting = (*reloaded)->get_weighting(x, 64);
            ASSERT_FALSE(weighting.empty());
            EXPECT_EQ(weighting.front().region.get().blockBiomeIndex, 2);
        }
        auto unchanged = (*reloaded)->preview_expand_biome_region({0, 64}, 128);
        ASSERT_TRUE(unchanged);
        EXPECT_TRUE(unchanged->empty());
    });

const GameTestRegistration LAYOUT_SHARED_SEAM_RELOAD(
    "WorldLayoutTopology", "GeneratedSeamRegionExpandsIdenticallyAfterReload",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        constexpr std::uint64_t SEED = 0x9841;
        auto parameters = generate_terrestrial_world_parameters(root, "garden", "small", SEED);
        ASSERT_TRUE(parameters) << parameters.error().what();
        auto original = WorldLayout::build_terrestrial_layout(root, **parameters, SEED);
        ASSERT_TRUE(original) << original.error().what();
        auto stored = original->to_json();
        ASSERT_TRUE(stored) << stored.error().what();
        auto layers = stored->get<JsonArray>("layers");
        ASSERT_TRUE(layers);

        int worldWidth = static_cast<int>((*parameters)->worldSize[0]);
        std::size_t index = 0;
        int y = 0;
        int top = 0;
        int first = 0;
        int last = 0;
        constexpr int GROWTH = 8;
        for (; index < layers->size(); ++index) {
            auto const& layer = (*layers)[index];
            auto boundaries = layer.get<JsonArray>("boundaries");
            ASSERT_TRUE(boundaries);
            if (boundaries->empty())
                continue;
            first = boundaries->front().as<std::int64_t>().value();
            last = boundaries->back().as<std::int64_t>().value();
            y = layer.get<std::int64_t>("yStart").value();
            top = index + 1 < layers->size()
                      ? (*layers)[index + 1].get<std::int64_t>("yStart").value()
                      : static_cast<int>((*parameters)->worldSize[1]);
            if (first > 0 && last < worldWidth - 1 && last - first > GROWTH && top > y + 1)
                break;
        }
        ASSERT_LT(index, layers->size());
        ++y;
        int width = first + (worldWidth - last) + GROWTH;
        List<RectI> const expected{RectI{first, y - 1, first + GROWTH / 2, top},
                                   RectI{last - GROWTH / 2, y - 1, last, top}};
        for (int x : {-worldWidth, 2 * worldWidth - 1}) {
            SCOPED_TRACE(x);
            auto generated = *original;
            auto loaded = WorldLayout::create(root, *stored);
            ASSERT_TRUE(loaded) << loaded.error().what();
            auto beforeReloadedEdit = (*loaded)->to_json();
            ASSERT_TRUE(beforeReloadedEdit);
            for (auto& layout : {std::ref(generated), std::ref(**loaded)}) {
                auto preview = layout.get().preview_expand_biome_region({x, y}, width);
                ASSERT_TRUE(preview) << preview.error().what();
                EXPECT_EQ(*preview, expected);
                ASSERT_TRUE(layout.get().expand_biome_region({x, y}, width));
            }
            auto generatedStore = generated.to_json();
            auto loadedStore = (*loaded)->to_json();
            ASSERT_TRUE(generatedStore && loadedStore);
            auto generatedLayers = generatedStore->get("layers");
            ASSERT_TRUE(generatedLayers);
            // Biome catalogues contain sets: loading them need not retain JSON array order.
            // Both edits must produce identical layers and leave their own catalogue unchanged.
            auto expectedGenerated = stored->set("layers", *generatedLayers);
            auto expectedReloaded = beforeReloadedEdit->set("layers", *generatedLayers);
            ASSERT_TRUE(expectedGenerated && expectedReloaded);
            EXPECT_EQ(*generatedStore, *expectedGenerated);
            EXPECT_EQ(*loadedStore, *expectedReloaded);
            auto expandedLayers = loadedStore->get<JsonArray>("layers");
            ASSERT_TRUE(expandedLayers);
            auto expanded = (*expandedLayers)[index].get<JsonArray>("boundaries");
            ASSERT_TRUE(expanded && !expanded->empty());
            EXPECT_EQ(expanded->front().as<std::int64_t>().value(), first + GROWTH / 2);
            EXPECT_EQ(expanded->back().as<std::int64_t>().value(), last - GROWTH / 2);
            auto left = (*loaded)->find_layer_and_cell(first + 1, y);
            auto right = (*loaded)->find_layer_and_cell(last - 1, y);
            ASSERT_TRUE(left && right);
            EXPECT_EQ(left->second, 0);
            EXPECT_EQ(right->second, expanded->size());
        }
    });

}  // namespace
