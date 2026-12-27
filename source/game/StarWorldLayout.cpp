import star.memory;
import star.json_extra;
import star.json;
import star.json_codec;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.game_types;
import star.liquid_types;
import star.bi_map;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.id_map;
import star.set;
import star.casting;
import star.strong_typedef;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.color;
import star.vector;
import star.logging;
import star.listener;
import std;
import star.string;
import star.format;

import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.spawn_type_database;
import star.biome;
import star.world_geometry;
import star.asset_source;
import star.assets;
import star.tile_damage;
import star.parallax;

import star.configuration;
import star.root;

import star.terrain_database;
import star.biome_database;

import star.static_random;
import star.math_common;
import star.algorithm;
namespace Star {

WorldRegion::WorldRegion()
    : terrainSelectorIndex(NULL_TERRAIN_SELECTOR_INDEX),
      foregroundCaveSelectorIndex(NULL_TERRAIN_SELECTOR_INDEX),
      backgroundCaveSelectorIndex(NULL_TERRAIN_SELECTOR_INDEX),
      blockBiomeIndex(NULL_BIOME_INDEX),
      environmentBiomeIndex(NULL_BIOME_INDEX) {}

namespace {

constexpr auto MAX_BIOME_INDEX = std::numeric_limits<BiomeIndex>::max();
constexpr auto MAX_TERRAIN_SELECTOR_INDEX = std::numeric_limits<TerrainSelectorIndex>::max();

auto layout_array(Json const& store, String const& field) {
    return json_detail::require_field(store, field).and_then([](auto value) {
        return value.get().array_ref();
    });
}

template <std::integral Integer>
std::expected<Integer, StarException>
layout_integer(Json const& value, String const& field,
               Integer minimum = std::numeric_limits<Integer>::min(),
               Integer maximum = std::numeric_limits<Integer>::max()) {
    auto number = value.exact_int();
    if (!number || std::cmp_less(*number, minimum) || std::cmp_greater(*number, maximum))
        return std::unexpected(
            JsonException::format("WorldLayout {} must be an integer in [{}, {}]", field, +minimum,
                                  +maximum));
    return static_cast<Integer>(*number);
}

std::expected<WorldRegion, StarException> read_world_region(Json const& store, BiomeIndex maxBiome,
                                                            TerrainSelectorIndex maxSelector) {
    WorldRegion result;
    auto readInteger = [&]<std::integral Integer>(String const& name, Integer& field,
                                                  Integer maximum =
                                                      std::numeric_limits<Integer>::max())
        -> std::expected<void, StarException> {
        auto value = json_detail::require_field(store, name).and_then([&](auto encoded) {
            return layout_integer<Integer>(encoded.get(), name, std::numeric_limits<Integer>::min(),
                                           maximum);
        });
        if (!value)
            return std::unexpected(std::move(value.error()));
        field = *value;
        return {};
    };
    if (auto read = readInteger("terrainSelectorIndex", result.terrainSelectorIndex, maxSelector);
        !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readInteger("foregroundCaveSelectorIndex", result.foregroundCaveSelectorIndex,
                                maxSelector);
        !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readInteger("backgroundCaveSelectorIndex", result.backgroundCaveSelectorIndex,
                                maxSelector);
        !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readInteger("blockBiomeIndex", result.blockBiomeIndex, maxBiome); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readInteger("environmentBiomeIndex", result.environmentBiomeIndex, maxBiome);
        !read)
        return std::unexpected(std::move(read.error()));

    auto& liquids = result.regionLiquids;
    if (auto read = readInteger("caveLiquid", liquids.caveLiquid); !read)
        return std::unexpected(std::move(read.error()));
    auto caveDensity = store.get<float>("caveLiquidSeedDensity");
    if (!caveDensity)
        return std::unexpected(std::move(caveDensity.error()));
    liquids.caveLiquidSeedDensity = *caveDensity;
    if (auto read = readInteger("oceanLiquid", liquids.oceanLiquid); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readInteger("oceanLiquidLevel", liquids.oceanLiquidLevel); !read)
        return std::unexpected(std::move(read.error()));
    auto encloseLiquids = store.get<bool>("encloseLiquids");
    if (!encloseLiquids)
        return std::unexpected(std::move(encloseLiquids.error()));
    liquids.encloseLiquids = *encloseLiquids;
    auto fillMicrodungeons = store.get<bool>("fillMicrodungeons");
    if (!fillMicrodungeons)
        return std::unexpected(std::move(fillMicrodungeons.error()));
    liquids.fillMicrodungeons = *fillMicrodungeons;

    auto readSelectors =
        [&](String const& field,
            List<TerrainSelectorIndex>& selectors) -> std::expected<void, StarException> {
        auto entries = layout_array(store, field);
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        selectors.reserve(entries->get().size());
        for (auto const& entry : entries->get()) {
            auto index = layout_integer(entry, field, NULL_TERRAIN_SELECTOR_INDEX, maxSelector);
            if (!index)
                return std::unexpected(std::move(index.error()));
            selectors.push_back(*index);
        }
        return {};
    };
    if (auto read = readSelectors("subBlockSelectorIndexes", result.subBlockSelectorIndexes); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read =
            readSelectors("foregroundOreSelectorIndexes", result.foregroundOreSelectorIndexes);
        !read)
        return std::unexpected(std::move(read.error()));
    if (auto read =
            readSelectors("backgroundOreSelectorIndexes", result.backgroundOreSelectorIndexes);
        !read)
        return std::unexpected(std::move(read.error()));
    return result;
}

}  // namespace

std::expected<WorldRegion, StarException> WorldRegion::create(Json const& store) {
    return read_world_region(store, MAX_BIOME_INDEX, MAX_TERRAIN_SELECTOR_INDEX);
}

Json WorldRegion::to_json() const {
    return JsonObject{{"terrainSelectorIndex", terrainSelectorIndex},
                      {"foregroundCaveSelectorIndex", foregroundCaveSelectorIndex},
                      {"backgroundCaveSelectorIndex", backgroundCaveSelectorIndex},

                      {"blockBiomeIndex", blockBiomeIndex},
                      {"environmentBiomeIndex", environmentBiomeIndex},

                      {"caveLiquid", regionLiquids.caveLiquid},
                      {"caveLiquidSeedDensity", regionLiquids.caveLiquidSeedDensity},

                      {"oceanLiquid", regionLiquids.oceanLiquid},
                      {"oceanLiquidLevel", regionLiquids.oceanLiquidLevel},

                      {"encloseLiquids", regionLiquids.encloseLiquids},
                      {"fillMicrodungeons", regionLiquids.fillMicrodungeons},

                      {"subBlockSelectorIndexes",
                       subBlockSelectorIndexes.transformed(Construct<Json>())},
                      {"foregroundOreSelectorIndexes",
                       foregroundOreSelectorIndexes.transformed(Construct<Json>())},
                      {"backgroundOreSelectorIndexes",
                       backgroundOreSelectorIndexes.transformed(Construct<Json>())}};
}

std::expected<WorldLayout::BlockNoise, StarException>
WorldLayout::BlockNoise::build(Json const& config, std::uint64_t seed) {
    BlockNoise result;
    auto readSeeded = [&](String const& key, std::uint64_t noiseSeed) {
        return config.get(key).and_then(
            [noiseSeed](Json const& value) { return PerlinF::create(value, noiseSeed); });
    };
    auto horizontal = readSeeded("horizontalNoise", static_random_u64(seed, "HorizontalNoise"));
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    result.horizontalNoise = std::move(*horizontal);
    auto vertical = readSeeded("verticalNoise", static_random_u64(seed, "VerticalNoise"));
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    result.verticalNoise = std::move(*vertical);
    auto axes = config.get("noise").and_then(PerlinF::parse_parameters);
    if (!axes)
        return std::unexpected(std::move(axes.error()));
    result.xNoise = PerlinF(*axes, static_random_u64(seed, "XNoise"));
    result.yNoise = PerlinF(*axes, static_random_u64(seed, "yNoise"));
    return result;
}

WorldLayout::BlockNoise::BlockNoise() = default;

std::expected<WorldLayout::BlockNoise, StarException>
WorldLayout::BlockNoise::create(Json const& store) {
    BlockNoise result;
    auto resulthorizontalNoiseResult1 = store.get("horizontalNoise");
    if (!resulthorizontalNoiseResult1)
        return std::unexpected(std::move(resulthorizontalNoiseResult1.error()));
    auto resulthorizontalNoisePerlin = PerlinF::create((*resulthorizontalNoiseResult1));
    if (!resulthorizontalNoisePerlin)
        return std::unexpected(std::move(resulthorizontalNoisePerlin.error()));
    result.horizontalNoise = std::move(*resulthorizontalNoisePerlin);
    auto resultverticalNoiseResult1 = store.get("verticalNoise");
    if (!resultverticalNoiseResult1)
        return std::unexpected(std::move(resultverticalNoiseResult1.error()));
    auto resultverticalNoisePerlin = PerlinF::create((*resultverticalNoiseResult1));
    if (!resultverticalNoisePerlin)
        return std::unexpected(std::move(resultverticalNoisePerlin.error()));
    result.verticalNoise = std::move(*resultverticalNoisePerlin);
    auto resultxNoiseResult1 = store.get("xNoise");
    if (!resultxNoiseResult1)
        return std::unexpected(std::move(resultxNoiseResult1.error()));
    auto resultxNoisePerlin = PerlinF::create((*resultxNoiseResult1));
    if (!resultxNoisePerlin)
        return std::unexpected(std::move(resultxNoisePerlin.error()));
    result.xNoise = std::move(*resultxNoisePerlin);
    auto resultyNoiseResult1 = store.get("yNoise");
    if (!resultyNoiseResult1)
        return std::unexpected(std::move(resultyNoiseResult1.error()));
    auto resultyNoisePerlin = PerlinF::create((*resultyNoiseResult1));
    if (!resultyNoisePerlin)
        return std::unexpected(std::move(resultyNoisePerlin.error()));
    result.yNoise = std::move(*resultyNoisePerlin);
    return result;
}

std::expected<Json, StarException> WorldLayout::BlockNoise::to_json() const {
    auto horizontal = horizontalNoise.to_json();
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    auto vertical = verticalNoise.to_json();
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    auto x = xNoise.to_json();
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = yNoise.to_json();
    if (!y)
        return std::unexpected(std::move(y.error()));
    return JsonObject{{"horizontalNoise", std::move(*horizontal)},
                      {"verticalNoise", std::move(*vertical)},
                      {"xNoise", std::move(*x)},
                      {"yNoise", std::move(*y)}};
}

namespace {

Vec2F noise_projection(int x, unsigned width) {
    float angle = (x / static_cast<float>(width)) * 2 * std::numbers::pi;
    float xc = std::sin(angle) / (2 * std::numbers::pi) * width;
    float zc = std::cos(angle) / (2 * std::numbers::pi) * width;
    return Vec2F(xc, zc);
}

std::expected<Vec2I, StarException>
apply_block_noise(WorldLayout::BlockNoise const& noise, Vec2I const& input, Vec2U const& worldSize,
                  Vec2F const& projection, auto&& sampleHorizontal, auto&& sampleVertical) {
    auto horizontal = sampleHorizontal();
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    auto x = noise.xNoise.get(projection[0], input[1], projection[1]);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto vertical = sampleVertical();
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    auto y = noise.yNoise.get(projection[0], input[1], projection[1]);
    if (!y)
        return std::unexpected(std::move(y.error()));
    Vec2I noisePos =
        Vec2I(std::floor(input[0] + *horizontal + *x), std::floor(input[1] + *vertical + *y));
    noisePos[1] = clamp<int>(noisePos[1], 0, worldSize[1]);

    return noisePos;
}

}  // namespace

std::expected<Vec2I, StarException> WorldLayout::BlockNoise::apply(Vec2I const& input,
                                                                   Vec2U const& worldSize) const {
    auto projection = noise_projection(input[0], worldSize[0]);
    return apply_block_noise(
        *this, input, worldSize, projection, [&] { return horizontalNoise.get(input[1]); },
        [&] { return verticalNoise.get(projection[0], projection[1]); });
}

std::expected<Vec2I, StarException>
WorldLayout::SamplingWindow::apply(BlockNoise const& noise, Vec2I const& input,
                                   Vec2U const& worldSize) {
    auto& column = vertical_[static_cast<unsigned>(input[0]) % RUN];
    bool reuseColumn = column && column->x == input[0];
    auto projection = reuseColumn ? column->projection : noise_projection(input[0], worldSize[0]);

    // Fill lazily: a later coordinate or axis must not report an error first.
    auto horizontal = [&]() -> std::expected<float, StarException> {
        auto& row = horizontal_[static_cast<unsigned>(input[1]) % RUN];
        if (row && row->y == input[1]) {
            ++horizontalHits;
            return row->value;
        }
        auto value = noise.horizontalNoise.get(input[1]);
        if (value)
            row = HorizontalSample{input[1], *value};
        return value;
    };
    auto vertical = [&]() -> std::expected<float, StarException> {
        if (reuseColumn) {
            ++verticalHits;
            return column->value;
        }
        auto value = noise.verticalNoise.get(projection[0], projection[1]);
        if (value)
            column = VerticalSample{input[0], projection, *value};
        return value;
    };
    return apply_block_noise(noise, input, worldSize, projection, horizontal, vertical);
}

std::expected<WorldLayout, StarException> WorldLayout::build_terrestrial_layout(
    Root& root, TerrestrialWorldParameters const& terrestrialParameters, std::uint64_t seed) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    TerrestrialLayerSettings layerSettings{.assets = **assets};

    WorldLayout layout(root);
    layout.worldSize_ = terrestrialParameters.worldSize;

    auto addLayer = [&](TerrestrialWorldParameters::TerrestrialLayer const& layer) {
        return layout.add_layer_(seed, terrestrialParameters, layer, layerSettings);
    };

    if (auto added = addLayer(terrestrialParameters.coreLayer); !added)
        return std::unexpected(std::move(added.error()));
    for (auto const& layer : terrestrialParameters.undergroundLayers | std::views::reverse) {
        if (auto added = addLayer(layer); !added)
            return std::unexpected(std::move(added.error()));
    }
    for (auto const& layer : {std::cref(terrestrialParameters.subsurfaceLayer),
                              std::cref(terrestrialParameters.surfaceLayer),
                              std::cref(terrestrialParameters.atmosphereLayer),
                              std::cref(terrestrialParameters.spaceLayer)}) {
        if (auto added = addLayer(layer.get()); !added)
            return std::unexpected(std::move(added.error()));
    }

    layout.regionBlending_ = terrestrialParameters.blendSize;
    if (terrestrialParameters.blockNoiseConfig) {
        auto blockNoiseResult = BlockNoise::build(terrestrialParameters.blockNoiseConfig, seed);
        if (!blockNoiseResult)
            return std::unexpected(std::move(blockNoiseResult.error()));
        layout.blockNoise_ = std::move((*blockNoiseResult));
    }
    if (terrestrialParameters.blendNoiseConfig) {
        auto blendNoise = PerlinF::create(terrestrialParameters.blendNoiseConfig,
                                          static_random_u64(seed, "BlendNoise"));
        if (!blendNoise)
            return std::unexpected(std::move(blendNoise.error()));
        layout.blendNoise_ = std::move((*blendNoise));
    }

    auto finalized = layout.finalize_(terrestrialParameters.skyColoring.mainColor);
    if (!finalized)
        return std::unexpected(std::move(finalized.error()));

    return layout;
}

std::expected<WorldLayout, StarException>
WorldLayout::build_asteroids_layout(Root& root, AsteroidsWorldParameters const& asteroidParameters,
                                    std::uint64_t seed) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));

    RandomSource randSource(seed);

    auto asteroidsConfig = (*assets)->json("/asteroids_worlds.config");
    if (!asteroidsConfig)
        return std::unexpected(std::move(asteroidsConfig.error()));
    auto terrains =
        json_detail::require_field(*asteroidsConfig, "terrains").and_then([](auto field) {
            return field.get().array_ref();
        });
    if (!terrains)
        return std::unexpected(std::move(terrains.error()));
    auto selectedTerrain = randSource.sample_ref(terrains->get());
    if (!selectedTerrain)
        return std::unexpected(std::move(selectedTerrain.error()));
    auto emptyTerrain = json_detail::require_field(*asteroidsConfig, "emptyTerrain");
    if (!emptyTerrain)
        return std::unexpected(std::move(emptyTerrain.error()));

    WorldLayout layout(root);
    layout.worldSize_ = asteroidParameters.worldSize;

    auto readRegion = [&](Json const& terrain) -> std::expected<RegionParams, StarException> {
        auto terrainSelector = terrain.get<String>("terrainSelector");
        if (!terrainSelector)
            return std::unexpected(std::move(terrainSelector.error()));
        auto fgCaveSelector = terrain.get<String>("caveSelector");
        if (!fgCaveSelector)
            return std::unexpected(std::move(fgCaveSelector.error()));
        auto bgCaveSelector = terrain.get<String>("bgCaveSelector");
        if (!bgCaveSelector)
            return std::unexpected(std::move(bgCaveSelector.error()));
        auto oreSelector = terrain.get<String>("oreSelector");
        if (!oreSelector)
            return std::unexpected(std::move(oreSelector.error()));
        auto subBlockSelector = terrain.get<String>("subBlockSelector");
        if (!subBlockSelector)
            return std::unexpected(std::move(subBlockSelector.error()));
        return RegionParams{.baseHeight = static_cast<int>(asteroidParameters.worldSize[1]) / 2,
                            .threatLevel = asteroidParameters.threatLevel,
                            .biomeName = asteroidParameters.asteroidBiome,
                            .terrainSelector = std::move(*terrainSelector),
                            .fgCaveSelector = std::move(*fgCaveSelector),
                            .bgCaveSelector = std::move(*bgCaveSelector),
                            .fgOreSelector = *oreSelector,
                            .bgOreSelector = std::move(*oreSelector),
                            .subBlockSelector = std::move(*subBlockSelector),
                            .regionLiquids = {}};
    };

    auto asteroidRegion = readRegion(selectedTerrain->get());
    if (!asteroidRegion)
        return std::unexpected(std::move(asteroidRegion.error()));
    auto emptyRegion = readRegion(emptyTerrain->get());
    if (!emptyRegion)
        return std::unexpected(std::move(emptyRegion.error()));

    if (auto added = layout.add_layer_(seed, 0, *emptyRegion); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            layout.add_layer_(seed, asteroidParameters.asteroidBottomLevel, *asteroidRegion);
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = layout.add_layer_(seed, asteroidParameters.asteroidTopLevel, *emptyRegion);
        !added)
        return std::unexpected(std::move(added.error()));

    layout.regionBlending_ = asteroidParameters.blendSize;
    auto noiseJson = asteroidsConfig->opt("blockNoise");
    if (!noiseJson)
        return std::unexpected(std::move(noiseJson.error()));
    if (*noiseJson) {
        auto blockNoiseResult = BlockNoise::build(**noiseJson, seed);
        if (!blockNoiseResult)
            return std::unexpected(std::move(blockNoiseResult.error()));
        layout.blockNoise_ = std::move((*blockNoiseResult));
    }

    layout.playerStartSearchRegions_.push_back(RectI(0, asteroidParameters.asteroidBottomLevel,
                                                     asteroidParameters.worldSize[0],
                                                     asteroidParameters.asteroidTopLevel));

    auto finalized = layout.finalize_(Color::PALETTE_BLACK);
    if (!finalized)
        return std::unexpected(std::move(finalized.error()));

    return layout;
}

std::expected<WorldLayout, StarException> WorldLayout::build_floating_dungeon_layout(
    Root& root, FloatingDungeonWorldParameters const& floatingDungeonParameters,
    std::uint64_t seed) {
    auto biomeDatabase = root.content().get<BiomeDatabase>();
    if (!biomeDatabase)
        return std::unexpected(std::move(biomeDatabase.error()));

    WorldLayout layout(root);
    layout.worldSize_ = floatingDungeonParameters.worldSize;

    RegionParams biomeRegion{.baseHeight = floatingDungeonParameters.dungeonSurfaceHeight,
                             .threatLevel = floatingDungeonParameters.threatLevel,
                             .biomeName = floatingDungeonParameters.biome,
                             .terrainSelector = {},
                             .fgCaveSelector = {},
                             .bgCaveSelector = {},
                             .fgOreSelector = {},
                             .bgOreSelector = {},
                             .subBlockSelector = {},
                             .regionLiquids = {}};
    if (auto added = layout.add_layer_(seed, 0, biomeRegion); !added)
        return std::unexpected(std::move(added.error()));

    auto mainColor = Color::PALETTE_BLACK;
    if (floatingDungeonParameters.biome) {
        auto sky = (*biomeDatabase)->biome_sky_coloring(*floatingDungeonParameters.biome, seed);
        if (!sky)
            return std::unexpected(std::move(sky.error()));
        mainColor = sky->mainColor;
    }
    if (auto finalized = layout.finalize_(mainColor); !finalized)
        return std::unexpected(std::move(finalized.error()));

    return layout;
}

WorldLayout::WorldLayout(Root& root) : root_(root), regionBlending_(0.0f) {}

std::expected<std::shared_ptr<WorldLayout>, StarException> WorldLayout::create(Root& root,
                                                                               Json const& store) {
    auto result = std::make_shared<WorldLayout>(root);
    auto terrainDatabase = root.content().get<TerrainDatabase>();
    if (!terrainDatabase)
        return std::unexpected(std::move(terrainDatabase.error()));

    auto worldSize = layout_array(store, "worldSize");
    if (!worldSize)
        return std::unexpected(std::move(worldSize.error()));
    auto const& dimensions = worldSize->get();
    if (dimensions.size() != 2)
        return std::unexpected(JsonException("WorldLayout worldSize must have two dimensions"));
    auto width = layout_integer<int>(dimensions[0], "world width", 1);
    if (!width)
        return std::unexpected(std::move(width.error()));
    auto height = layout_integer<int>(dimensions[1], "world height", 1);
    if (!height)
        return std::unexpected(std::move(height.error()));
    result->worldSize_ = Vec2U{static_cast<unsigned>(*width), static_cast<unsigned>(*height)};

    auto biomes = layout_array(store, "biomes");
    if (!biomes)
        return std::unexpected(std::move(biomes.error()));
    auto biomeCount = biomes->get().size();
    if (biomeCount > MAX_BIOME_INDEX)
        return std::unexpected(JsonException("WorldLayout biome catalog exceeds 255 entries"));
    result->biomes_.reserve(biomeCount);
    for (auto const& value : biomes->get()) {
        auto parsed = Biome::create(root, value);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result->biomes_.push_back(std::make_shared<Biome>(std::move(*parsed)));
    }
    auto terrainSelectors = layout_array(store, "terrainSelectors");
    if (!terrainSelectors)
        return std::unexpected(std::move(terrainSelectors.error()));
    auto selectorCount = terrainSelectors->get().size();
    if (selectorCount > MAX_TERRAIN_SELECTOR_INDEX)
        return std::unexpected(JsonException("WorldLayout terrain selector catalog is too large"));
    result->terrainSelectors_.reserve(selectorCount);
    auto maxBiome = static_cast<BiomeIndex>(biomeCount);
    auto maxSelector = static_cast<TerrainSelectorIndex>(selectorCount);
    for (auto const& value : terrainSelectors->get()) {
        auto parsed = (*terrainDatabase)->load_selector(value);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result->terrainSelectors_.push_back(std::move(*parsed));
    }
    auto layers = layout_array(store, "layers");
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    result->layers_.reserve(layers->get().size());
    int minimumY = 0;
    for (auto const& value : layers->get()) {
        auto yStart = json_detail::require_field(value, "yStart").and_then([&](auto encoded) {
            return layout_integer(encoded.get(), "yStart", minimumY, *height);
        });
        if (!yStart)
            return std::unexpected(std::move(yStart.error()));
        minimumY = *yStart;

        auto boundaries = layout_array(value, "boundaries");
        if (!boundaries)
            return std::unexpected(std::move(boundaries.error()));
        auto cells = layout_array(value, "cells");
        if (!cells)
            return std::unexpected(std::move(cells.error()));
        auto const& cellRecords = cells->get();
        if (cellRecords.empty() || cellRecords.size() - 1 != boundaries->get().size())
            return std::unexpected(
                JsonException("WorldLayout layer needs one more cell than boundaries"));

        WorldLayer layer;
        layer.yStart = *yStart;
        int minimumX = 0;
        for (auto const& boundary : boundaries->get()) {
            auto position = layout_integer(boundary, "boundary", minimumX, *width);
            if (!position)
                return std::unexpected(std::move(position.error()));
            minimumX = *position;
            layer.boundaries.push_back(*position);
        }

        bool shareWrap = false;
        auto marker = value.find("wrapsSharedRegion");
        if (!marker)
            return std::unexpected(std::move(marker.error()));
        if (*marker) {
            auto share = (*marker)->get().as<bool>();
            if (!share)
                return std::unexpected(std::move(share.error()));
            shareWrap = *share;
        }
        auto independentCells = cellRecords.size();
        // Equal legacy edge records may still denote two independent regions.
        if (shareWrap) {
            if (independentCells < 2 || cellRecords[0] != cellRecords[independentCells - 1])
                return std::unexpected(
                    JsonException("WorldLayout wrapsSharedRegion needs two matching edge cells"));
            --independentCells;
        }
        for (std::size_t i = 0; i < independentCells; ++i) {
            auto region = read_world_region(cellRecords[i], maxBiome, maxSelector);
            if (!region)
                return std::unexpected(std::move(region.error()));
            layer.cells.push_back(std::make_shared<WorldRegion>(std::move(*region)));
        }
        if (shareWrap)
            layer.cells.push_back(layer.cells[0]);
        result->layers_.push_back(std::move(layer));
    }
    auto storedRegionBlending = store.get<float>("regionBlending");
    if (!storedRegionBlending)
        return std::unexpected(std::move(storedRegionBlending.error()));
    result->regionBlending_ = std::move((*storedRegionBlending));
    auto resultmBlockNoiseJson = store.opt("blockNoise");
    if (!resultmBlockNoiseJson)
        return std::unexpected(std::move(resultmBlockNoiseJson.error()));
    if (*resultmBlockNoiseJson) {
        auto value = BlockNoise::create(**resultmBlockNoiseJson);
        if (!value)
            return std::unexpected(std::move(value.error()));
        result->blockNoise_ = std::move(*value);
    }
    auto resultmBlendNoiseJson = store.opt("blendNoise");
    if (!resultmBlendNoiseJson)
        return std::unexpected(std::move(resultmBlendNoiseJson.error()));
    if (*resultmBlendNoiseJson) {
        auto value = PerlinF::create(**resultmBlendNoiseJson);
        if (!value)
            return std::unexpected(std::move(value.error()));
        result->blendNoise_ = std::move(*value);
    }
    auto searchRegions = layout_array(store, "playerStartSearchRegions");
    if (!searchRegions)
        return std::unexpected(std::move(searchRegions.error()));
    result->playerStartSearchRegions_.reserve(searchRegions->get().size());
    for (auto const& region : searchRegions->get()) {
        auto rect = region.as<RectI>();
        if (!rect)
            return std::unexpected(std::move(rect.error()));
        result->playerStartSearchRegions_.push_back(*rect);
    }
    return result;
}

std::expected<Json, StarException> WorldLayout::to_json() const {
    auto autoterrainDatabaseResult1 = this->get_root_().content().get<TerrainDatabase>();
    if (!autoterrainDatabaseResult1)
        return std::unexpected(std::move(autoterrainDatabaseResult1.error()));
    auto terrainDatabase = std::move((*autoterrainDatabaseResult1));

    JsonArray biomes;
    biomes.reserve(biomes_.size());
    for (auto const& biome : biomes_) {
        auto stored = biome->to_json();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        biomes.push_back(std::move(*stored));
    }
    Json blockNoise;
    if (blockNoise_) {
        auto stored = blockNoise_->to_json();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        blockNoise = std::move(*stored);
    }
    Json blendNoise;
    if (blendNoise_) {
        auto stored = blendNoise_->to_json();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        blendNoise = std::move(*stored);
    }
    return JsonObject{{"worldSize", json_from_vec2u(worldSize_)},
                      {"biomes", std::move(biomes)},
                      {"terrainSelectors",
                       transform<JsonArray>(terrainSelectors_,
                                            [terrainDatabase](auto const& selector) {
                                                return terrainDatabase->store_selector(selector);
                                            })},
                      {"layers", layers_.transformed([](WorldLayer const& layer) -> Json {
                           JsonArray boundaries;
                           boundaries.reserve(layer.boundaries.size());
                           std::ranges::transform(layer.boundaries, std::back_inserter(boundaries),
                                                  Construct<Json>());
                           JsonArray cells;
                           auto cellCount = layer.cells.size();
                           cells.reserve(cellCount);
                           bool shareWrap =
                               cellCount > 1 && layer.cells[0] == layer.cells[cellCount - 1];
                           auto end = layer.cells.end();
                           if (shareWrap)
                               --end;
                           std::ranges::transform(layer.cells.begin(), end,
                                                  std::back_inserter(cells),
                                                  std::mem_fn(&WorldRegion::to_json));
                           if (shareWrap)
                               cells.push_back(cells[0]);
                           JsonObject store{{"yStart", layer.yStart},
                                            {"boundaries", std::move(boundaries)},
                                            {"cells", std::move(cells)}};
                           if (shareWrap)
                               store["wrapsSharedRegion"] = true;
                           return store;
                       })},
                      {"regionBlending", regionBlending_},
                      {"blockNoise", std::move(blockNoise)},
                      {"blendNoise", std::move(blendNoise)},
                      {"playerStartSearchRegions",
                       playerStartSearchRegions_.transformed(json_from_recti)}};
}

std::optional<WorldLayout::BlockNoise> const& WorldLayout::block_noise() const {
    return blockNoise_;
}

std::optional<PerlinF> const& WorldLayout::blend_noise() const {
    return blendNoise_;
}

List<RectI> const& WorldLayout::player_start_search_regions() const& {
    return playerStartSearchRegions_;
}

WorldLayout::WeightingRow WorldLayout::weighting_row_(int y) const {
    // Unlike editing, sampling below the first start has no layer. At repeated
    // starts the exact row uses the first match, the row above uses the last.
    auto yi = std::lower_bound(layers_.begin(), layers_.end(), y,
                               [](WorldLayer const& layer, int y) { return layer.yStart < y; });
    if (yi == layers_.end() || yi->yStart != y) {
        if (yi == layers_.begin())
            return {.y = y};
        --yi;
    }

    auto index = static_cast<std::size_t>(yi - layers_.begin());
    WeightingRow row{.y = y, .layer = index};
    if (regionBlending_ == 0.0f)
        return row;

    if (y - yi->yStart < (regionBlending_ / 2)) {
        if (yi != layers_.begin()) {
            row.adjacent = index - 1;
            row.weight = 0.5f + (y - yi->yStart) / regionBlending_;
            row.adjacentWeight = 1.0f - row.weight;
        }
    } else if (auto next = yi + 1;
               next != layers_.end() && y > next->yStart - (regionBlending_ / 2)) {
        row.adjacent = index + 1;
        row.adjacentWeight = 0.5f - (next->yStart - y) / regionBlending_;
        row.weight = 1.0f - row.adjacentWeight;
    }
    return row;
}

WorldLayout::WeightingColumn WorldLayout::weighting_column_(std::size_t layerIndex, int x) const {
    auto const& layer = layers_[layerIndex];
    WeightingColumn column{.layer = layerIndex, .x = x};
    if (layer.cells.empty())
        return column;
    std::tie(column.cell, column.wrappedX) = find_containing_cell_(layer, x);
    if (regionBlending_ == 0.0f) {
        column.inner = column.total = 1.0f;
        return column;
    }

    auto cellWeighting = [&](std::size_t cellIndex, int cellX) -> float {
        int xMin = 0;
        if (cellIndex > 0)
            xMin = layer.boundaries[cellIndex - 1];

        int xMax = worldSize_[0];
        if (cellIndex < layer.boundaries.size())
            xMax = layer.boundaries[cellIndex];

        if (cellX > (xMin + xMax) / 2.0f)
            return std::clamp<float>(0.5f - (cellX - xMax) / regionBlending_, 0.0f, 1.0f);
        else
            return std::clamp<float>(0.5f - (xMin - cellX) / regionBlending_, 0.0f, 1.0f);
    };

    column.inner = cellWeighting(column.cell, column.wrappedX);
    auto [leftIndex, leftX] = left_cell_(layer, column.cell, column.wrappedX);
    column.left = cellWeighting(leftIndex, leftX);
    auto [rightIndex, rightX] = right_cell_(layer, column.cell, column.wrappedX);
    column.right = cellWeighting(rightIndex, rightX);
    column.total = column.inner + column.left + column.right;
    return column;
}

template <typename Lookup>
WorldLayout::RegionWeightings
WorldLayout::combine_weightings_(WeightingRow const& row, Lookup&& column) const {
    RegionWeightings weighting;
    auto addLayer = [&](std::size_t index, float weightFactor) {
        auto const& weights = column(index);
        if (weights.total <= 0.0f)
            return;
        auto const& layer = layers_[index];
        float scale = weightFactor / weights.total;
        float inner = weights.inner * scale;
        float left = weights.left * scale;
        float right = weights.right * scale;
        if (inner > 0.0f)
            weighting.push_back(RegionWeighting{inner, weights.wrappedX,
                                                std::cref(*layer.cells[weights.cell])});
        if (left > 0.0f) {
            auto [cell, x] = left_cell_(layer, weights.cell, weights.wrappedX);
            weighting.push_back(RegionWeighting{left, x, std::cref(*layer.cells[cell])});
        }
        if (right > 0.0f) {
            auto [cell, x] = right_cell_(layer, weights.cell, weights.wrappedX);
            weighting.push_back(RegionWeighting{right, x, std::cref(*layer.cells[cell])});
        }
    };
    if (row.layer != NO_LAYER)
        addLayer(row.layer, row.weight);
    if (row.adjacent != NO_LAYER)
        addLayer(row.adjacent, row.adjacentWeight);

    if (weighting.size() > 1)
        std::sort(weighting.begin(), weighting.end(),
                  [](RegionWeighting const& lhs, RegionWeighting const& rhs) {
                      return lhs.weight > rhs.weight;
                  });
    return weighting;
}

WorldLayout::RegionWeightings WorldLayout::get_weighting(int x, int y) const {
    return combine_weightings_(weighting_row_(y), [&](std::size_t index) {
        return weighting_column_(index, x);
    });
}

WorldLayout::RegionWeightings
WorldLayout::SamplingWindow::get_weighting(WorldLayout const& layout, int x, int y) {
    ++weightingCalls;
    auto& row = rows_[static_cast<unsigned>(y) % rows_.size()];
    bool hit = row && row->y == y;
    if (!hit)
        row = layout.weighting_row_(y);

    auto column = [&](std::size_t index) -> WeightingColumn const& {
        auto& entry = columns_[(static_cast<unsigned>(x) + index * RUN) % columns_.size()];
        if (entry.layer != index || entry.x != x) {
            entry = layout.weighting_column_(index, x);
            hit = false;
        }
        return entry;
    };
    auto weighting = layout.combine_weightings_(*row, column);
    weightingHits += hit;
    return weighting;
}

std::expected<List<RectI>, StarException>
WorldLayout::preview_add_biome_region(Vec2I const& position, int width) const {
    auto layerIndex = find_layer(position[1]);
    if (!layerIndex || width <= 0 || worldSize_[0] == 0)
        return List<RectI>{};
    int x = WorldGeometry(worldSize_).xwrap(position[0]);
    return region_edit_rects_(add_region_edit_(*layerIndex, x, width));
}

std::expected<List<RectI>, StarException>
WorldLayout::preview_expand_biome_region(Vec2I const& position, int width) const {
    auto edit = expand_region_edit_(position, width);
    if (!edit)
        return std::unexpected(std::move(edit.error()));
    return *edit ? region_edit_rects_(**edit) : List<RectI>{};
}

std::expected<void, StarException> WorldLayout::set_layer_environment_biome(Vec2I const& position) {
    if (layers_.empty())
        return std::unexpected(StarException("Cannot set an environment biome without a layer"));
    auto [layerIndex, cellIndex] = find_layer_and_cell(position[0], position[1]);
    auto const& cells = layers_[layerIndex].cells;
    auto targetBiomeIndex = cells[cellIndex]->blockBiomeIndex;
    auto biome = get_biome(targetBiomeIndex);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    for (auto const& cell : cells)
        cell->environmentBiomeIndex = targetBiomeIndex;
    return {};
}

std::expected<void, StarException>
WorldLayout::add_biome_region(TerrestrialWorldParameters const& terrestrialParameters,
                              std::uint64_t seed, Vec2I const& position, String biomeName,
                              String const& subBlockSelector, int width) {
    auto layerIndex = find_layer(position[1]);
    if (!layerIndex || width <= 0 || worldSize_[0] == 0)
        return {};

    auto const& layer = layers_[*layerIndex];
    auto [cellIndex, x] = find_containing_cell_(layer, position[0]);
    auto edit = add_region_edit_(*layerIndex, x, width);
    auto const& source = *layer.cells[cellIndex];

    auto terrestrialLayer = std::cref(terrestrialParameters.coreLayer);
    auto matchLayer = [&](TerrestrialWorldParameters::TerrestrialLayer const& candidate) {
        if (candidate.layerMinHeight == layer.yStart)
            terrestrialLayer = std::cref(candidate);
    };
    for (auto const& undergroundLayer : terrestrialParameters.undergroundLayers)
        matchLayer(undergroundLayer);
    matchLayer(terrestrialParameters.subsurfaceLayer);
    matchLayer(terrestrialParameters.surfaceLayer);
    matchLayer(terrestrialParameters.atmosphereLayer);
    matchLayer(terrestrialParameters.spaceLayer);
    int baseHeight = terrestrialLayer.get().layerBaseHeight;

    auto oldBiome = get_biome(source.blockBiomeIndex);
    if (!oldBiome)
        return std::unexpected(std::move(oldBiome.error()));
    auto biomeDatabase = get_root_().content().get<BiomeDatabase>();
    if (!biomeDatabase)
        return std::unexpected(std::move(biomeDatabase.error()));
    auto biome = (*biomeDatabase)
                     ->create_biome(biomeName, static_random_u64(seed, "BiomeSeed"), baseHeight,
                                    terrestrialParameters.threatLevel);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    (*biome)->ores = oldBiome->get()->ores;
    auto subBlockCount = (*biome)->subBlocks.size();

    auto restoreCatalogs = make_scope_exit(
        [this, biomeCount = biomes_.size(), selectorCount = terrainSelectors_.size()] {
            biomes_.resize(biomeCount);
            terrainSelectors_.resize(selectorCount);
        });
    auto biomeIndex = register_biome_(std::move(*biome));
    if (!biomeIndex)
        return std::unexpected(std::move(biomeIndex.error()));

    WorldRegion newRegion;
    newRegion.terrainSelectorIndex = source.terrainSelectorIndex;
    newRegion.foregroundCaveSelectorIndex = source.foregroundCaveSelectorIndex;
    newRegion.backgroundCaveSelectorIndex = source.backgroundCaveSelectorIndex;
    newRegion.foregroundOreSelectorIndexes = source.foregroundOreSelectorIndexes;
    newRegion.backgroundOreSelectorIndexes = source.backgroundOreSelectorIndexes;
    newRegion.regionLiquids = source.regionLiquids;
    newRegion.environmentBiomeIndex = source.environmentBiomeIndex;
    newRegion.blockBiomeIndex = *biomeIndex;

    if (subBlockCount != 0) {
        auto terrainDatabase = get_root_().content().get<TerrainDatabase>();
        if (!terrainDatabase)
            return std::unexpected(std::move(terrainDatabase.error()));
        TerrainSelectorParameters parameters(get_root_().random());
        parameters.worldWidth = worldSize_[0];
        parameters.baseHeight = baseHeight;
        newRegion.subBlockSelectorIndexes.reserve(subBlockCount);
        for (std::size_t i = 0; i < subBlockCount; ++i) {
            auto selector =
                (*terrainDatabase)
                    ->create_named_selector(subBlockSelector,
                                            parameters.with_seed(
                                                static_random_u64(seed, i, "subBlocks")));
            if (!selector)
                return std::unexpected(std::move(selector.error()));
            auto selectorIndex = append_fresh_terrain_selector_(std::move(*selector));
            if (!selectorIndex)
                return std::unexpected(std::move(selectorIndex.error()));
            newRegion.subBlockSelectorIndexes.push_back(*selectorIndex);
        }
    }

    apply_region_edit_(edit, std::make_shared<WorldRegion>(std::move(newRegion)));
    restoreCatalogs.release();
    return {};
}

std::expected<void, StarException> WorldLayout::expand_biome_region(Vec2I const& position,
                                                                    int newWidth) {
    auto edit = expand_region_edit_(position, newWidth);
    if (!edit)
        return std::unexpected(std::move(edit.error()));
    if (*edit) {
        auto const& plan = **edit;
        apply_region_edit_(plan, layers_[plan.layerIndex].cells[plan.cellIndex]);
    }
    return {};
}

std::optional<std::size_t> WorldLayout::find_layer(int y) const {
    if (layers_.empty())
        return std::nullopt;
    auto next = std::ranges::upper_bound(layers_, y, {}, &WorldLayer::yStart);
    return next == layers_.begin() ? 0 : static_cast<std::size_t>(next - layers_.begin() - 1);
}

std::pair<std::size_t, std::size_t> WorldLayout::find_layer_and_cell(int x, int y) const {
    auto layerIndex = *find_layer(y);
    return {layerIndex, find_containing_cell_(layers_[layerIndex], x).first};
}

WorldLayout::WorldLayer::WorldLayer() : yStart(0) {}

WorldLayout::RegionEdit WorldLayout::add_region_edit_(std::size_t layerIndex, int x,
                                                      int width) const {
    width = std::min(width, static_cast<int>(worldSize_[0]));
    // A one-column seed ends at the selected X (at 1 instead of 0 on the seam).
    std::int64_t left = std::max(1, x) - 1 - (width - 1) / 2;
    return {layerIndex, 0, left, left + width, 0};
}

std::expected<std::optional<WorldLayout::RegionEdit>, StarException>
WorldLayout::expand_region_edit_(Vec2I const& position, int width) const {
    auto layerIndex = find_layer(position[1]);
    int worldWidth = static_cast<int>(worldSize_[0]);
    if (!layerIndex || width <= 0 || worldWidth == 0)
        return std::nullopt;

    width = std::min(width, worldWidth);
    auto const& layer = layers_[*layerIndex];
    if (layer.cells.size() == 1) {
        auto logged =
            get_root_().logger().info("Cannot expand region as it already fills the layer");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return std::nullopt;
    }

    auto cellIndex = find_containing_cell_(layer, position[0]).first;
    bool lastCell = cellIndex == layer.cells.size() - 1;
    int left = cellIndex == 0 ? 0 : layer.boundaries[cellIndex - 1];
    int right = lastCell ? worldWidth : layer.boundaries[cellIndex];
    if ((cellIndex == 0 || lastCell) && layer.cells.front() == layer.cells.back()) {
        left = layer.boundaries.back() - worldWidth;
        right = layer.boundaries.front();
    }

    int previousWidth = right - left;
    if (width <= previousWidth) {
        auto logged = get_root_()
                          .logger()
                          .info("New cell width ({}) must be greater than current cell width {}!",
                                width, previousWidth);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return std::nullopt;
    }

    std::int64_t expandedLeft = left - (width - previousWidth) / 2;
    return RegionEdit{*layerIndex, cellIndex, expandedLeft, expandedLeft + width, previousWidth};
}

List<RectI> WorldLayout::region_edit_rects_(RegionEdit const& edit) const {
    int worldWidth = static_cast<int>(worldSize_[0]);
    int bottom = layers_[edit.layerIndex].yStart;
    int top = edit.layerIndex + 1 < layers_.size() ? layers_[edit.layerIndex + 1].yStart
                                                   : static_cast<int>(worldSize_[1]);
    auto width = edit.right - edit.left;
    if (width == worldWidth)
        return {RectI{0, bottom, worldWidth, top}};

    auto rect = [&](std::int64_t left, std::int64_t right) {
        // Leave seam-crossing rectangles intact for the storage consumer.
        if (right < 0) {
            left += worldWidth;
            right += worldWidth;
        } else if (right > std::numeric_limits<int>::max()) {
            left -= worldWidth;
            right -= worldWidth;
        }
        return RectI{static_cast<int>(left), bottom, static_cast<int>(right), top};
    };
    if (edit.previousWidth == 0)
        return {rect(edit.left, edit.right)};
    auto addedLeft = (width - edit.previousWidth) / 2;
    auto oldLeft = edit.left + addedLeft;
    auto oldRight = oldLeft + edit.previousWidth;
    if (addedLeft == 0)
        return {rect(oldRight, edit.right)};
    return {rect(oldRight, edit.right), rect(edit.left, oldLeft)};
}

void WorldLayout::apply_region_edit_(RegionEdit const& edit, std::shared_ptr<WorldRegion> region) {
    auto& layer = layers_[edit.layerIndex];
    int worldWidth = static_cast<int>(worldSize_[0]);
    if (edit.right - edit.left == worldWidth) {
        layer.cells.front() = std::move(region);
        layer.cells.resize(1);
        layer.boundaries.clear();
        return;
    }

    // Overlay at most two canonical spans in order, retaining untouched cells and trimming
    // only cells at the edit's edges. No temporary split layer or sorting is needed.
    Deque<int> boundaries;
    Deque<std::shared_ptr<WorldRegion>> cells;
    std::size_t source = 0;
    int lastEnd = 0;
    auto sourceEnd = [&] {
        return source < layer.boundaries.size() ? layer.boundaries[source] : worldWidth;
    };
    auto append = [&](std::shared_ptr<WorldRegion> const& cell, int end) {
        if (!cells.empty())
            boundaries.push_back(lastEnd);
        cells.push_back(cell);
        lastEnd = end;
    };
    auto replace = [&](int left, int right) {
        while (source < layer.cells.size() && sourceEnd() < left) {
            append(layer.cells[source], sourceEnd());
            ++source;
        }
        if (lastEnd < left)
            append(layer.cells[source], left);
        if (left < right)
            append(region, right);
        while (source < layer.cells.size() && sourceEnd() <= right)
            ++source;
    };

    if (edit.left < 0) {
        replace(0, static_cast<int>(edit.right));
        replace(static_cast<int>(edit.left + worldWidth), worldWidth);
    } else if (edit.right > worldWidth) {
        replace(0, static_cast<int>(edit.right - worldWidth));
        replace(static_cast<int>(edit.left), worldWidth);
    } else {
        replace(static_cast<int>(edit.left), static_cast<int>(edit.right));
    }
    while (source < layer.cells.size()) {
        append(layer.cells[source], sourceEnd());
        ++source;
    }

    layer.boundaries = std::move(boundaries);
    layer.cells = std::move(cells);
}

std::expected<BiomeIndex, StarException>
WorldLayout::register_biome_(std::shared_ptr<Biome const> biome) {
    auto foundIndex = biomes_.index_of(biome);
    if (foundIndex != npos)
        return static_cast<BiomeIndex>(foundIndex + 1);
    if (biomes_.size() == MAX_BIOME_INDEX)
        return std::unexpected(StarException("WorldLayout biome catalog is full (255 entries)"));

    biomes_.push_back(std::move(biome));
    return static_cast<BiomeIndex>(biomes_.size());
}

std::expected<TerrainSelectorIndex, StarException> WorldLayout::append_fresh_terrain_selector_(
    std::shared_ptr<TerrainSelector const>&& terrainSelector) {
    if (terrainSelectors_.size() == MAX_TERRAIN_SELECTOR_INDEX)
        return std::unexpected(StarException("WorldLayout terrain selector catalog is full"));
    terrainSelectors_.push_back(std::move(terrainSelector));
    return static_cast<TerrainSelectorIndex>(terrainSelectors_.size());
}

std::expected<WorldRegion, StarException>
WorldLayout::build_region_(std::uint64_t seed, RegionParams const& regionParams) {
    auto terrainDatabase = get_root_().content().get<TerrainDatabase>();
    if (!terrainDatabase)
        return std::unexpected(std::move(terrainDatabase.error()));
    auto biomeDatabase = get_root_().content().get<BiomeDatabase>();
    if (!biomeDatabase)
        return std::unexpected(std::move(biomeDatabase.error()));

    auto originalSelectors = terrainSelectors_.size();
    auto rollbackSelectors = make_scope_exit([&] { terrainSelectors_.resize(originalSelectors); });
    auto createSelector = [&](String const& name, TerrainSelectorParameters const& parameters)
        -> std::expected<TerrainSelectorIndex, StarException> {
        auto selector = (*terrainDatabase)->create_named_selector(name, parameters);
        if (!selector)
            return std::unexpected(std::move(selector.error()));
        return append_fresh_terrain_selector_(std::move(*selector));
    };

    WorldRegion region;
    TerrainSelectorParameters baseSelectorParameters(get_root_().random());
    baseSelectorParameters.worldWidth = worldSize_[0];
    baseSelectorParameters.baseHeight = regionParams.baseHeight;

    auto terrainSelectorParameters =
        baseSelectorParameters.with_seed(static_random_u64(seed, "Terrain"));
    if (regionParams.terrainSelector) {
        auto selector = createSelector(*regionParams.terrainSelector, terrainSelectorParameters);
        if (!selector)
            return std::unexpected(std::move(selector.error()));
        region.terrainSelectorIndex = *selector;
    }
    if (regionParams.fgCaveSelector) {
        auto selector = createSelector(*regionParams.fgCaveSelector,
                                       baseSelectorParameters.with_seed(
                                           static_random_u64(seed, "ForegroundCaveSeed")));
        if (!selector)
            return std::unexpected(std::move(selector.error()));
        region.foregroundCaveSelectorIndex = *selector;
    }
    if (regionParams.bgCaveSelector) {
        auto selector = createSelector(*regionParams.bgCaveSelector,
                                       baseSelectorParameters.with_seed(
                                           static_random_u64(seed, "BackgroundCave")));
        if (!selector)
            return std::unexpected(std::move(selector.error()));
        region.backgroundCaveSelectorIndex = *selector;
    }
    if (regionParams.biomeName) {
        auto biome =
            (*biomeDatabase)
                ->create_biome(*regionParams.biomeName, static_random_u64(seed, "BiomeSeed"),
                               regionParams.baseHeight, regionParams.threatLevel);
        if (!biome)
            return std::unexpected(std::move(biome.error()));

        if (regionParams.subBlockSelector) {
            auto count = (*biome)->subBlocks.size();
            region.subBlockSelectorIndexes.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                auto selector = createSelector(*regionParams.subBlockSelector,
                                               terrainSelectorParameters.with_seed(
                                                   static_random_u64(seed, i, "subBlocks")));
                if (!selector)
                    return std::unexpected(std::move(selector.error()));
                region.subBlockSelectorIndexes.push_back(*selector);
            }
        }

        for (auto const& [index, ore] : std::views::enumerate((*biome)->ores)) {
            auto parameters = terrainSelectorParameters.with_commonality(ore.second);
            auto oreIndex = static_cast<std::size_t>(index);
            if (regionParams.fgOreSelector) {
                auto selector =
                    createSelector(*regionParams.fgOreSelector,
                                   parameters.with_seed(
                                       static_random_u64(seed, oreIndex, "FGOreSelector")));
                if (!selector)
                    return std::unexpected(std::move(selector.error()));
                region.foregroundOreSelectorIndexes.push_back(*selector);
            }
            if (regionParams.bgOreSelector) {
                auto selector =
                    createSelector(*regionParams.bgOreSelector,
                                   parameters.with_seed(
                                       static_random_u64(seed, oreIndex, "BGOreSelector")));
                if (!selector)
                    return std::unexpected(std::move(selector.error()));
                region.backgroundOreSelectorIndexes.push_back(*selector);
            }
        }

        auto index = register_biome_(std::move(*biome));
        if (!index)
            return std::unexpected(std::move(index.error()));
        region.blockBiomeIndex = *index;
        region.environmentBiomeIndex = *index;
    }

    region.regionLiquids = regionParams.regionLiquids;
    rollbackSelectors.release();
    return region;
}

std::expected<void, StarException> WorldLayout::add_layer_(std::uint64_t seed, int yStart,
                                                           RegionParams const& regionParams) {
    WorldLayer layer;
    layer.yStart = yStart;
    auto builtRegion = build_region_(seed, regionParams);
    if (!builtRegion)
        return std::unexpected(std::move(builtRegion.error()));
    layer.cells.push_back(std::make_shared<WorldRegion>(std::move(*builtRegion)));

    layers_.push_back(std::move(layer));
    return {};
}

std::expected<void, StarException>
WorldLayout::add_layer_(std::uint64_t seed, TerrestrialWorldParameters const& parameters,
                        TerrestrialWorldParameters::TerrestrialLayer const& terrestrialLayer,
                        TerrestrialLayerSettings& settings) {
    if (auto paired = terrestrialLayer.validate_secondary_regions(); !paired)
        return paired;
    int yStart = terrestrialLayer.layerMinHeight;
    int yBase = terrestrialLayer.layerBaseHeight;
    auto makeRegionParams = [&](TerrestrialWorldParameters::TerrestrialRegion const& region) {
        return RegionParams{.baseHeight = yBase,
                            .threatLevel = parameters.threatLevel,
                            .biomeName = region.biome,
                            .terrainSelector = region.blockSelector,
                            .fgCaveSelector = region.fgCaveSelector,
                            .bgCaveSelector = region.bgCaveSelector,
                            .fgOreSelector = region.fgOreSelector,
                            .bgOreSelector = region.bgOreSelector,
                            .subBlockSelector = region.subBlockSelector,
                            .regionLiquids = {.caveLiquid = region.caveLiquid,
                                              .caveLiquidSeedDensity = region.caveLiquidSeedDensity,
                                              .oceanLiquid = region.oceanLiquid,
                                              .oceanLiquidLevel = region.oceanLiquidLevel,
                                              .encloseLiquids = region.encloseLiquids,
                                              .fillMicrodungeons = region.fillMicrodungeons}};
    };

    WorldLayer layer;
    layer.yStart = yStart;

    List<float> relativeRegionSizes;
    relativeRegionSizes.reserve(3 * (1 + terrestrialLayer.secondaryRegions.size()));
    float totalRelativeSize = 0.0;
    int mix = 0;
    auto primaryRegionParams = makeRegionParams(terrestrialLayer.primaryRegion);
    auto primaryRegion = build_region_(seed, primaryRegionParams);
    if (!primaryRegion)
        return std::unexpected(std::move(primaryRegion.error()));
    BiomeIndex primaryEnvironmentBiomeIndex = primaryRegion->environmentBiomeIndex;

    Set<BiomeIndex> spawnBiomeIndexes;
    auto const& subRegionSize = terrestrialLayer.subRegionSizeRange;

    auto addRegion = [&](RegionParams const& regionParams, RegionParams const& subRegionParams,
                         Vec2F const& regionSizeRange) -> std::expected<void, StarException> {
        auto builtRegion = build_region_(seed, regionParams);
        if (!builtRegion)
            return std::unexpected(std::move(builtRegion.error()));
        auto builtSubRegion = build_region_(seed, subRegionParams);
        if (!builtSubRegion)
            return std::unexpected(std::move(builtSubRegion.error()));
        if (!settings.useSecondaryEnvironmentBiomeIndex) {
            auto useSecondary =
                settings.assets.json("/terrestrial_worlds.config:useSecondaryEnvironmentBiomeIndex")
                    .and_then(&Json::as<bool>);
            if (!useSecondary)
                return std::unexpected(std::move(useSecondary.error()));
            settings.useSecondaryEnvironmentBiomeIndex = *useSecondary;
        }
        if (!*settings.useSecondaryEnvironmentBiomeIndex)
            builtRegion->environmentBiomeIndex = primaryEnvironmentBiomeIndex;
        builtSubRegion->environmentBiomeIndex = builtRegion->environmentBiomeIndex;

        if (regionParams.biomeName == parameters.primaryBiome)
            spawnBiomeIndexes.add(builtRegion->blockBiomeIndex);
        if (subRegionParams.biomeName == parameters.primaryBiome)
            spawnBiomeIndexes.add(builtSubRegion->blockBiomeIndex);

        auto region = std::make_shared<WorldRegion>(std::move(*builtRegion));
        layer.cells.push_back(region);
        layer.cells.push_back(std::make_shared<WorldRegion>(std::move(*builtSubRegion)));
        layer.cells.push_back(std::move(region));
        auto sampledRegionSize =
            static_random_float_range(regionSizeRange[0], regionSizeRange[1], seed, ++mix, yStart);
        if (!sampledRegionSize)
            return std::unexpected(std::move(sampledRegionSize.error()));
        float regionRelativeSize = *sampledRegionSize;
        auto subregionRelativeSize =
            static_random_float_range(subRegionSize[0], subRegionSize[1], seed, ++mix, yStart);
        if (!subregionRelativeSize)
            return std::unexpected(std::move(subregionRelativeSize.error()));
        float subRegionRelativeSize = *subregionRelativeSize;
        totalRelativeSize += regionRelativeSize;

        if (subRegionRelativeSize >= 1.0f)
            return std::unexpected(
                StarException("Relative size of subRegion must be less than 1.0!"));

        subRegionRelativeSize *= regionRelativeSize;
        regionRelativeSize -= subRegionRelativeSize;

        relativeRegionSizes.push_back(regionRelativeSize / 2);
        relativeRegionSizes.push_back(subRegionRelativeSize);
        relativeRegionSizes.push_back(regionRelativeSize / 2);
        return {};
    };

    // construct list of region cells and relative sizes
    if (auto added = addRegion(primaryRegionParams,
                               makeRegionParams(terrestrialLayer.primarySubRegion), Vec2F(1, 1));
        !added)
        return std::unexpected(std::move(added.error()));
    for (std::size_t i = 0; i < terrestrialLayer.secondaryRegions.size(); ++i) {
        auto added = addRegion(makeRegionParams(terrestrialLayer.secondaryRegions[i]),
                               makeRegionParams(terrestrialLayer.secondarySubRegions[i]),
                               terrestrialLayer.secondaryRegionSizeRange);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }

    // construct boundaries based on normalized sizes
    auto initialBoundary =
        static_random_i32_range(0, worldSize_[0] - 1, seed, yStart, "LayerOffset");
    if (!initialBoundary)
        return std::unexpected(std::move(initialBoundary.error()));
    int nextBoundary = *initialBoundary;
    layer.boundaries.push_back(nextBoundary);
    for (std::size_t i = 0; i + 1 < relativeRegionSizes.size(); ++i) {
        int regionSize =
            static_cast<int>(worldSize_[0]) * (relativeRegionSizes[i] / totalRelativeSize);
        nextBoundary += regionSize;
        layer.boundaries.push_back(nextBoundary);
    }

    // wrap cells + boundaries
    for (;;) {
        auto last = layer.boundaries.last();
        if (!last)
            return std::unexpected(std::move(last.error()));
        if (last->get() <= static_cast<int>(worldSize_[0]))
            break;
        auto cell = layer.cells.take_back();
        if (!cell)
            return std::unexpected(std::move(cell.error()));
        layer.cells.push_front(std::move(*cell));
        auto boundary = layer.boundaries.take_back();
        if (!boundary)
            return std::unexpected(std::move(boundary.error()));
        layer.boundaries.push_front(*boundary - worldSize_[0]);
    }
    auto lastCell = layer.cells.last();
    if (!lastCell)
        return std::unexpected(std::move(lastCell.error()));
    layer.cells.push_front(lastCell->get());
    if (!settings.playerStartSearchYRange) {
        auto range = settings.assets.json("/world_template.config:playerStartSearchYRange")
                         .and_then(&Json::as<std::int64_t>);
        if (!range)
            return std::unexpected(std::move(range.error()));
        settings.playerStartSearchYRange = static_cast<int>(*range);
    }
    int yRange = *settings.playerStartSearchYRange;
    int i = 0;
    int lastBoundary = 0;
    for (auto const& region : layer.cells) {
        int nextBoundary = std::move(
            i < static_cast<int>(layer.boundaries.size()) ? layer.boundaries[i] : worldSize_[0]);
        if (spawnBiomeIndexes.contains(region->blockBiomeIndex))
            playerStartSearchRegions_.push_back(
                RectI(lastBoundary, std::max(0, yBase - yRange), nextBoundary,
                      std::min(static_cast<int>(worldSize_[1]), yBase + yRange)));
        lastBoundary = nextBoundary;
        i++;
    }

    layers_.push_back(std::move(layer));
    return {};
}

std::expected<void, StarException> WorldLayout::finalize_(Color mainSkyColor) {
    std::sort(layers_.begin(), layers_.end(),
              [](WorldLayer const& a, WorldLayer const& b) { return a.yStart < b.yStart; });

    // Post-process all parallaxes
    for (auto const& biome : biomes_) {
        if (biome->parallax) {
            auto faded = biome->parallax->fade_to_sky_color(mainSkyColor);
            if (!faded)
                return std::unexpected(std::move(faded.error()));
        }
    }
    return {};
}

std::pair<std::size_t, int> WorldLayout::find_containing_cell_(WorldLayer const& layer,
                                                               int x) const {
    x = WorldGeometry(worldSize_).xwrap(x);
    auto xi = std::lower_bound(layer.boundaries.begin(), layer.boundaries.end(), x);
    return {xi - layer.boundaries.begin(), x};
}

std::pair<std::size_t, int> WorldLayout::left_cell_(WorldLayer const& layer, std::size_t cellIndex,
                                                    int x) const {
    if (cellIndex == 0)
        return {layer.cells.size() - 1, x + static_cast<int>(worldSize_[0])};
    else
        return {cellIndex - 1, x};
}

std::pair<std::size_t, int> WorldLayout::right_cell_(WorldLayer const& layer, std::size_t cellIndex,
                                                     int x) const {
    if (cellIndex >= layer.cells.size() - 1)
        return {0, x - static_cast<int>(worldSize_[0])};
    else
        return {cellIndex + 1, x};
}

}  // namespace Star
